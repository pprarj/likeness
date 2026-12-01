#include "ActorSliders.h"

#include "CancelableDelay.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

namespace Likeness::Core::ActorSliders
{
    namespace
    {
        namespace fs = std::filesystem;
        using Clock  = std::chrono::steady_clock;

        // RaceMenu's CharGen.SaveCharacterPreset(Actor, string) writes
        // SKSE\Plugins\CharGen\Presets\<name>.jslot (chargen.psc, line 84-85).
        constexpr auto kClass    = "CharGen";
        constexpr auto kFunction = "SaveCharacterPreset";
        constexpr auto kTempName = "Likeness_Slider_Read";
        constexpr auto kFolder   = "Data/SKSE/Plugins/CharGen/Presets";

        // How long a read waits for the Papyrus VM. A heavy script order can
        // keep its queue busy for tens of seconds; past this the Generate goes
        // on with the described sliders only.
        constexpr auto kTimeout = std::chrono::seconds(10);

        // Every field below is touched on the game thread only; the VM
        // callback and the timeout hop back to it through the task queue.
        struct Pending
        {
            std::uint32_t     id{ 0 };
            Clock::time_point sentAt{};
            std::vector<Done> waiters;
            // The deadline thread; cancelled when the read settles, so no
            // "timed out after the read was already settled" line follows
            // every read ~10 s later (B13 item 1).
            std::shared_ptr<CancelableDelay> deadline;
        };

        std::optional<Pending> g_pending;
        std::uint32_t          g_nextId = 0;

        fs::path TempPath() { return fs::path(kFolder) / (std::string(kTempName) + ".jslot"); }

        void RemoveTemp(const char* a_when)
        {
            std::error_code ec;
            if (fs::remove(TempPath(), ec)) {
                spdlog::info("[sliders] temporary preset removed ({})", a_when);
            } else if (ec) {
                spdlog::warn("[sliders] temporary preset NOT removed ({}): {}", a_when, ec.message());
            }
        }

        void Settle(Pending a_pending, KeepCurrent::SliderRead a_read)
        {
            if (a_pending.deadline) {
                a_pending.deadline->Cancel();
            }
            for (auto& waiter : a_pending.waiters) {
                waiter(a_read);
            }
        }

        // Game thread. a_returned: the VM answered the call (the file may
        // still be missing or unreadable); false: the timeout.
        void Finish(std::uint32_t a_id, bool a_returned)
        {
            if (!g_pending || g_pending->id != a_id) {
                spdlog::info("[sliders] #{} {} after the read was already settled - ignored",
                    a_id, a_returned ? "answered" : "timed out");
                if (a_returned) {
                    // The answer of a read that timed out: its file landed late.
                    RemoveTemp("late answer");
                }
                return;
            }
            Pending pending = std::move(*g_pending);
            g_pending.reset();
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - pending.sentAt).count();

            KeepCurrent::SliderRead read;
            if (!a_returned) {
                read.why = std::format("RaceMenu did not answer the preset save in {} ms", ms);
                spdlog::warn("[sliders] #{} {} - the Generate goes on with the described sliders only",
                    a_id, read.why);
                Settle(std::move(pending), std::move(read));
                return;
            }

            std::string text;
            {
                std::ifstream stream(TempPath(), std::ios::binary);
                if (stream) {
                    std::ostringstream buffer;
                    buffer << stream.rdbuf();
                    text = buffer.str();
                }
            }
            RemoveTemp("read");
            if (text.empty()) {
                read.why = "RaceMenu returned but wrote no preset";
            } else {
                read = KeepCurrent::ParseCustomSliders(text);
            }
            if (read.ok) {
                spdlog::info("[sliders] #{} {} extended slider(s) read from the character's preset "
                             "({} bytes, {} ms)", a_id, read.sliders.size(), text.size(), ms);
            } else {
                spdlog::warn("[sliders] #{} not read: {} ({} bytes, {} ms) - the Generate goes on "
                             "with the described sliders only", a_id, read.why, text.size(), ms);
            }
            Settle(std::move(pending), std::move(read));
        }

        class Returned : public RE::BSScript::IStackCallbackFunctor
        {
        public:
            explicit Returned(std::uint32_t a_id) :
                _id(a_id)
            {}

            // The VM's thread: only hop to the game thread.
            void operator()(RE::BSScript::Variable) override
            {
                spdlog::info("[sliders] #{} {}.{} returned", _id, kClass, kFunction);
                if (auto* tasks = SKSE::GetTaskInterface()) {
                    const auto id = _id;
                    tasks->AddTask([id]() { Finish(id, true); });
                }
            }

            void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

        private:
            std::uint32_t _id;
        };
    }

    void Read(Done a_done)
    {
        if (g_pending) {
            spdlog::info("[sliders] #{} still waiting - this Generate joins it", g_pending->id);
            g_pending->waiters.push_back(std::move(a_done));
            return;
        }
        const auto fail = [&](const std::string& a_why) {
            spdlog::warn("[sliders] not asked: {} - the Generate goes on with the described "
                         "sliders only", a_why);
            KeepCurrent::SliderRead read;
            read.why = a_why;
            a_done(std::move(read));
        };

        auto* vm     = RE::BSScript::Internal::VirtualMachine::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!vm || !player) {
            fail(vm ? "there is no player" : "there is no Papyrus VM");
            return;
        }

        // A file left by an earlier call is not this call's answer.
        RemoveTemp("before asking");

        const auto id = ++g_nextId;
        g_pending = Pending{ id, Clock::now(), {} };
        g_pending->waiters.push_back(std::move(a_done));

        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(new Returned(id));
        auto* args = RE::MakeFunctionArguments(static_cast<RE::Actor*>(player), std::string(kTempName));
        if (!vm->DispatchStaticCall(kClass, kFunction, args, callback)) {
            spdlog::warn("[sliders] #{} DispatchStaticCall({}.{}) refused", id, kClass, kFunction);
            auto pending = std::move(*g_pending);
            g_pending.reset();
            KeepCurrent::SliderRead read;
            read.why = "the Papyrus call was refused";
            Settle(std::move(pending), std::move(read));
            return;
        }
        spdlog::info("[sliders] #{} {}.{}(player, \"{}\") dispatched", id, kClass, kFunction, kTempName);

        // Settle() cancels it. A Finish that still lands for a settled read
        // (the deadline fired in the same instant) keeps its guard above.
        g_pending->deadline = CancelableDelay::Start(kTimeout, [id]() {
            if (auto* tasks = SKSE::GetTaskInterface()) {
                tasks->AddTask([id]() { Finish(id, false); });
            }
        });
    }
}
