// plugin.cpp
// Likeness
//
// Spike do aplicador (c4) - the project rules: "assim que a Fase 0 fechar,
// o primeiro alvo e um spike minimo do aplicador com spec chumbado." Menor
// prova possivel de "dirigir um rosto por codigo": trocar de interface com o
// SKEE, obter BodyMorph, e chamar SetMorph num ator vivo com um nome/valor
// de slider chumbados (nao enumerados - isso e trabalho da Fase 1).
//
// O que este spike NAO prova: o resultado visual. the project rules -
// "todos os testes acontecem no final do desenvolvimento, sem excecao" - o
// rosto muda de fato ou nao e item de the test plan, nao uma afirmacao
// feita aqui. O que este spike PROVA, se compilar e nao crashar: que a
// sequencia inteira (mensagem SKSE -> QueryInterface -> chamada virtual no
// binario real do SKEE) executa sem erro, com log de cada passo.
//
// Tambem testa, de graca (mesmo handshake ja em maos), se QueryInterface(
// "Preset") volta nao-nulo - resolve verification item V004 empiricamente em
// vez de so por leitura de fonte.
//
// Segundo spike, hotkey separada (verification item V011, the test plan
// T002): candidato TESNPC::UpdateMorphs para o gap de commit/regen de
// c1/c2/c3. Essa funcao NAO existe na CommonLibSSE-NG vendorizada - e
// declarada na mao via REL::ID(24713) (so o lado AE, confirmado via
// meh321/AddressLibraryDatabase; SE nao confirmado, guardado atras de
// REL::Module::IsAE()). RISCO MAIOR que o spike de c4: e uma funcao interna
// nao documentada, com um parametro cujo proposito real e desconhecido
// ("unk1" na unica fonte que a menciona, o header de hook legado do SKEE) -
// chamada com nullptr por falta de melhor informacao. Ver o comentario
// detalhado junto da funcao abaixo antes de apertar essa hotkey.

#include "Api/Api.h"
#include "Api/ApiCore.h"
#include "Core/Applier.h"
#include "Core/BenchKeys.h"
#include "Core/Catalog.h"
#include "Core/Log.h"
#include "Core/Overlay.h"
#include "Core/PresetExport.h"
#include "Core/RegenBench.h"
#include "Version.h"

#include "../extern/skee-modderresource/IPluginInterface.h"

namespace
{
	// ---------------------------------------------------------------------
	// Spec chumbado do spike. Nao vem de enumeracao nem de spec de usuario -
	// isso e trabalho de fases posteriores (Fase 1 catalogo, Fase 3
	// resolvedor). Marcado ASSUMPTION por the project rules; registrado em
	// the verification log.
	// ---------------------------------------------------------------------

	// Nome REAL de morph, vindo do dump do catalogo (T003, 2026-08-08):
	// "RMWSword" e um morph de posicionamento de arma do XPMSE, presente e
	// avaliado nesta modlist (410 ocorrencias na tabela do BodyMorph).
	// Substituiu o placeholder "Likeness_Spike_Test" conforme T003 passo 7.
	// ASSUMPTION: o efeito visual esperado ao re-rodar T001 (espada equipada
	// e sacada) e um deslocamento na posicao da espada - inferido do
	// proposito do morph, nao testado ainda. O valor persiste no cosave sob
	// a chave "Likeness" ate ser limpo - usar save descartavel. Ver
	// verification item V013.
	constexpr auto kSpikeMorphName = "RMWSword";
	constexpr auto kSpikeMorphKey = "Likeness";
	constexpr float kSpikeMorphValue = 1.0f;

	// The bench keys' scancodes live in Core/BenchKeys.h, with the router the
	// input sink uses. They are off unless "benchKeys" is true (D107).
	namespace Bench = Likeness::Core::BenchKeys;

	// Read once at kInputLoaded, before the sink is registered; the sink only
	// reads it afterwards, so no lock.
	bool g_benchKeysEnabled = false;

	// ASSUMPTION: indice de slider chumbado para o teste de escrita de c3.
	// kJaw_ForwardBack escolhido so por estar no meio da lista (early research
	// notes, section c3) - nenhum motivo alem de existir. Nao
	// confirmado contra efeito visual esperado. Ver verification item V013.
	constexpr float kSpikeFaceMorphValue = 1.0f;

	SKEE::IInterfaceMap* g_skeeInterfaceMap = nullptr;

	// Troca de interface com o SKEE (the early research notes secao C.0).
	// Idempotente: so despacha a mensagem se ainda nao tiver um mapa.
	SKEE::IInterfaceMap* GetSkeeInterfaceMap()
	{
		if (g_skeeInterfaceMap) {
			return g_skeeInterfaceMap;
		}

		SKEE::InterfaceExchangeMessage msg;
		msg.interfaceMap = nullptr;

		const bool dispatched = SKSE::GetMessagingInterface()->Dispatch(
			static_cast<std::uint32_t>(SKEE::InterfaceExchangeMessage::kMessage_ExchangeInterface),
			&msg,
			sizeof(msg),
			"skee");

		spdlog::info(
			"[skee] Dispatch(kMessage_ExchangeInterface, \"skee\") returned {}, "
			"interfaceMap = {}",
			dispatched, static_cast<const void*>(msg.interfaceMap));

		g_skeeInterfaceMap = msg.interfaceMap;
		return g_skeeInterfaceMap;
	}

	void RunSpike()
	{
		spdlog::info("[spike-c4] hotkey pressed, starting BodyMorph spike");

		auto* interfaceMap = GetSkeeInterfaceMap();
		if (!interfaceMap) {
			spdlog::error(
				"[skee] SKEE interface map is null - is RaceMenu/SKEE installed "
				"and loaded before Likeness in the load order?");
			return;
		}

		// V004 (the verification log): testa empiricamente se "Preset" e alcancavel
		// de fora, sem chamar SavePreset/LoadPreset (so a presenca importa
		// para esta pergunta).
		auto* presetIface = interfaceMap->QueryInterface("Preset");
		spdlog::info(
			"[spike-c4] QueryInterface(\"Preset\") = {} ({})",
			static_cast<const void*>(presetIface),
			presetIface
				? "non-null - Preset interface is reachable externally"
				: "null - Preset interface is not reachable externally, as expected");

		auto* bodyMorphIface = interfaceMap->QueryInterface("BodyMorph");
		if (!bodyMorphIface) {
			spdlog::error("[spike-c4] QueryInterface(\"BodyMorph\") returned null");
			return;
		}

		auto* bodyMorph = static_cast<SKEE::IBodyMorphInterface*>(bodyMorphIface);
		spdlog::info("[spike-c4] BodyMorph interface obtained, GetVersion() = {}",
			bodyMorph->GetVersion());

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			spdlog::error("[spike-c4] PlayerCharacter singleton is null");
			return;
		}

		spdlog::info("[spike-c4] SetMorph(player, \"{}\", \"{}\", {})",
			kSpikeMorphName, kSpikeMorphKey, kSpikeMorphValue);
		bodyMorph->SetMorph(player, kSpikeMorphName, kSpikeMorphKey, kSpikeMorphValue);

		const float readBack = bodyMorph->GetMorph(player, kSpikeMorphName, kSpikeMorphKey);
		spdlog::info("[spike-c4] GetMorph readback = {}", readBack);

		spdlog::info("[spike-c4] ApplyBodyMorphs(player, /*deferUpdate*/ false)");
		bodyMorph->ApplyBodyMorphs(player, false);

		spdlog::info("[spike-c4] UpdateModelWeight(player, /*immediate*/ true)");
		bodyMorph->UpdateModelWeight(player, true);

		spdlog::info(
			"[spike-c4] spike sequence completed without crash. Visual result "
			"not evaluated here - checked in a later in-game test pass.");
	}

	// TESNPC::UpdateMorphs nao existe na CommonLibSSE-NG vendorizada
	// (confirmado por commonlib-scout, busca exaustiva). Declarada na mao,
	// no mesmo padrao que a propria lib usa internamente para
	// TESNPC::ChangeHeadPart (src/RE/T/TESNPC.cpp), mas com REL::ID(24713)
	// isolado (so o numero AE) em vez de RELOCATION_ID(se, ae) - porque o ID
	// SE nao foi encontrado em nenhuma fonte consultada (the verification log
	// V011). REL::ID sozinho nao sabe distinguir runtime (confirmado:
	// REL::ID::offset() nao faz switch nenhum) - por isso o guard
	// REL::Module::IsAE() no chamador e obrigatorio, nao opcional.
	//
	// Assinatura (BGSHeadPart*, BSFaceGenNiNode*) para a variante singular
	// "UpdateMorph" e (void*, BSFaceGenNiNode*) para a plural "UpdateMorphs"
	// vieram do header de hook legado do SKEE (skee64/Hooks_chargen.h,
	// codigo LE, enderecos hardcoded ali NAO usados aqui) - o primeiro
	// parametro da variante plural e literalmente chamado "unk1" na unica
	// fonte que a documenta. Chamado com nullptr por falta de informacao
	// melhor; ASSUMPTION, ver verification item V011.
	// DESABILITADO em 2026-08-08 (D005). A rodada de teste
	// T002 provou que chamar UpdateMorphs com unk1=nullptr crasha
	// (EXCEPTION_ACCESS_VIOLATION, [rcx+0x18] com RCX=0, cadeia
	// 24713 -> 26832 -> 26844 - crash-2026-08-09-00-03-15.log). O candidato
	// esta descartado e o unk1 nao sera cacado (SPEC.md licao L10) - a
	// chamada nativa foi removida para ninguem re-executar um crash
	// conhecido por acidente. A funcao fica como marcador ate a bancada da
	// Fase 2 substituir este spike inteiro.
	bool CallTESNPC_UpdateMorphs(RE::TESNPC* a_npc, RE::BSFaceGenNiNode* a_faceNode)
	{
		spdlog::warn(
			"[spike-updatemorphs] candidate DISCARDED (confirmed crash with "
			"unk1=nullptr in an earlier test round) - native call disabled, "
			"nothing was executed. npc={}, faceNode={}.",
			static_cast<const void*>(a_npc), static_cast<const void*>(a_faceNode));
		return false;
	}

	void RunSpikeUpdateMorphs()
	{
		spdlog::info(
			"[spike-updatemorphs] hotkey pressed, starting TESNPC::UpdateMorphs "
			"spike (face morph write + commit/regen candidate)");

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			spdlog::error("[spike-updatemorphs] PlayerCharacter singleton is null");
			return;
		}

		auto* npc = player->GetActorBase();
		if (!npc) {
			spdlog::error("[spike-updatemorphs] GetActorBase() is null");
			return;
		}

		if (!npc->faceData) {
			spdlog::error(
				"[spike-updatemorphs] TESNPC::faceData is null - nada para "
				"escrever, abortando antes de qualquer chamada nativa");
			return;
		}

		spdlog::info(
			"[spike-updatemorphs] faceData->morphs[kJaw_ForwardBack] antes = {}",
			npc->faceData->morphs[RE::TESNPC::FaceData::Morphs::kJaw_ForwardBack]);

		npc->faceData->morphs[RE::TESNPC::FaceData::Morphs::kJaw_ForwardBack] = kSpikeFaceMorphValue;

		spdlog::info(
			"[spike-updatemorphs] faceData->morphs[kJaw_ForwardBack] escrito = {}",
			kSpikeFaceMorphValue);

		auto* faceNode = player->GetFaceNodeSkinned();
		if (!faceNode) {
			spdlog::error(
				"[spike-updatemorphs] GetFaceNodeSkinned() is null - write done, "
				"but there is no node to pass to the commit/regen candidate. "
				"Stopping here (this can be normal if the actor is not fully "
				"loaded yet).");
			return;
		}

		CallTESNPC_UpdateMorphs(npc, faceNode);

		spdlog::info(
			"[spike-updatemorphs] spike sequence completed without crash. "
			"Visual result not evaluated here - checked in a later in-game "
			"test pass.");
	}

	// "benchKeys" in Likeness.jsonc (or Likeness.settings.json on top of it).
	// Only a JSON true turns the bench on; anything else keeps it off, and a
	// value that is not a boolean says so. Not in the plugin API's settings
	// schema, so another mod cannot switch it on (D107).
	void ReadBenchKeysSetting()
	{
		const auto loaded = Likeness::Api::Settings::LoadEffective(
			Likeness::Api::Settings::kConfigPath, Likeness::Api::Settings::kOverlayPath);
		const auto field = loaded.root.find("benchKeys");
		if (field == loaded.root.end()) {
			g_benchKeysEnabled = false;
			return;
		}
		if (!field->is_boolean()) {
			spdlog::warn("[bench] \"benchKeys\" must be true or false - keeping the bench keys off");
			g_benchKeysEnabled = false;
			return;
		}
		g_benchKeysEnabled = field->get<bool>();
	}

	// One line at load says whether the bench keys act. Only with them on do
	// the per-key lines of the old phases follow.
	void LogBenchKeys()
	{
		if (!g_benchKeysEnabled) {
			spdlog::info(
				"[bench] bench keys off - only the overlay hotkey acts "
				"(\"benchKeys\": false or absent)");
			return;
		}
		spdlog::info(
			"[bench] bench keys ON (\"benchKeys\": true) - internal test keys act on the "
			"player: Numpad * / - / + / 7 / 8 / 9 / 0 / 1");
		const auto overlayScancode = Likeness::Core::Overlay::HotkeyScancode();
		if (Bench::IsBenchKey(overlayScancode)) {
			spdlog::warn(
				"[bench] the overlay hotkey (scancode 0x{:X}) is also a bench key - "
				"the overlay wins, that bench key never runs",
				overlayScancode);
		}
		spdlog::info(
			"[spike-c4] hotkey scancode 0x{:X} (Numpad Multiply)",
			Bench::kSpikeBodyMorph);
		spdlog::info(
			"[spike-updatemorphs] hotkey scancode 0x{:X} (Numpad Subtract) - "
			"runtime is {}",
			Bench::kSpikeUpdateMorphs,
			REL::Module::IsAE() ? "AE (candidate ID available)" : "not AE (candidate disabled)");
		spdlog::info(
			"[catalog] re-dump hotkey scancode 0x{:X} (Numpad Plus)",
			Bench::kCatalogDump);
		spdlog::info(
			"[bench] commit/regen bench - Numpad 7 = (a) write only, "
			"Numpad 8 = (f) SKEE commit pair, Numpad 9 = (g) Load3D "
			"(save before 9).");
		spdlog::info(
			"[jslot-export] Numpad 0 (scancode 0x{:X}) exports the "
			"player's current face as a .jslot preset.",
			Bench::kPresetExport);
		spdlog::info(
			"[applier] Numpad 1 (scancode 0x{:X}) resolves "
			"Likeness_Spec.json against the live catalog and writes the "
			"Likeness_Resolved preset.",
			Bench::kApplySpec);
	}

	class InputSink : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		static InputSink* GetSingleton()
		{
			static InputSink singleton;
			return &singleton;
		}

		RE::BSEventNotifyControl ProcessEvent(
			RE::InputEvent* const* a_event,
			RE::BSTEventSource<RE::InputEvent*>*) override
		{
			Likeness::Core::Overlay::OnInputPoll();
			if (!a_event) {
				return RE::BSEventNotifyControl::kContinue;
			}

			for (auto event = *a_event; event; event = event->next) {
				if (event->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) {
					continue;
				}

				const auto* button = static_cast<const RE::ButtonEvent*>(event);
				// A release is "not pressed" (Value() == 0), not IsUp(): IsUp() also wants
				// a held time above zero, which a very quick tap may not have, and the
				// overlay opens on the key up (D104).
				const bool isUp = !button->IsPressed();
				if (!button->IsDown() && !isUp) {
					continue;
				}

				// Keyboard only. Every scancode below is a DirectInput
				// KEYBOARD code, but GetIDCode() reports the button index for
				// mouse (0-7) and the button mask for gamepad, so those
				// devices can collide with a low keyboard scancode - a
				// gamepad D-pad up (0x01) would read as Escape. Harmless
				// while the hotkeys were all numpad; became a real hazard the
				// moment overlayHotkey started letting players pick keys like
				// Escape or the top-row digits by name.
				// RE::InputEvent::GetDevice - InputEvent.h:39
				// RE::INPUT_DEVICE::kKeyboard - InputDevices.h:10
				if (button->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
					continue;
				}

				if (RE::UI::GetSingleton()->IsMenuOpen(RE::Console::MENU_NAME)) {
					continue;
				}

				// Only the overlay hotkey acts on a key up (it opens there);
				// every other hotkey stays on the key down.
				if (isUp) {
					if (button->GetIDCode() == Likeness::Core::Overlay::HotkeyScancode()) {
						Likeness::Core::Overlay::OnHotkeyUp();
					}
					continue;
				}

				// The overlay hotkey is checked before any bench key, and with the
				// bench off a bench key does nothing and logs nothing (D107).
				switch (Bench::Route(button->GetIDCode(),
					Likeness::Core::Overlay::HotkeyScancode(), g_benchKeysEnabled)) {
				case Bench::Action::kOverlay:
					// Fase 6: overlay toggle. Only opens while RaceSexMenu is
					// on screen (checked inside - SPEC Fase 6); closes from
					// anywhere. The gate (D104) closes on this key down and
					// opens on the key up that follows.
					Likeness::Core::Overlay::OnHotkeyDown();
					break;
				case Bench::Action::kSpikeBodyMorph:
					RunSpike();
					break;
				case Bench::Action::kSpikeUpdateMorphs:
					RunSpikeUpdateMorphs();
					break;
				case Bench::Action::kCatalogDump:
					Likeness::Core::Catalog::Dump(GetSkeeInterfaceMap());
					break;
				case Bench::Action::kRegenWriteOnly:
					Likeness::Core::RegenBench::RunWriteOnly();
					break;
				case Bench::Action::kRegenSkeeCommit:
					Likeness::Core::RegenBench::RunSkeeCommit(GetSkeeInterfaceMap());
					break;
				case Bench::Action::kRegenLoad3D:
					Likeness::Core::RegenBench::RunLoad3D();
					break;
				case Bench::Action::kPresetExport:
					Likeness::Core::PresetExport::RunExport();
					break;
				case Bench::Action::kApplySpec:
					Likeness::Core::Applier::RunApplySpec();
					break;
				case Bench::Action::kNone:
					break;
				}
			}

			return RE::BSEventNotifyControl::kContinue;
		}

		InputSink(const InputSink&) = delete;
		InputSink(InputSink&&) = delete;
		InputSink& operator=(const InputSink&) = delete;
		InputSink& operator=(InputSink&&) = delete;

	private:
		InputSink() = default;
		~InputSink() override = default;
	};

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg) {
			return;
		}

		if (a_msg->type == Likeness::Api::RequestMessageType()) {
			// A plugin asking for the Likeness interface (api/LikenessAPI.h).
			// The type cannot collide with SKSE's own (0..8).
			Likeness::Api::HandleRequestMessage(a_msg->sender, a_msg->data, a_msg->dataLen);
		} else if (a_msg->type == SKSE::MessagingInterface::kPostLoad) {
			// Fase 6: acquire the PrismaUI API pointer (all SKSE plugins are
			// loaded by now - the framework header itself recommends this
			// moment). View creation stays deferred to the first hotkey
			// press (no D3D/Ultralight renderer exists yet at kPostLoad).
			Likeness::Core::Overlay::InitializeApi();
			// The plugin API listeners: every plugin is loaded, so whether the
			// Lifecast is there no longer depends on load order; it asks at
			// kPostPostLoad, which every listener gets after this (D108).
			Likeness::Api::RegisterListeners();
		} else if (a_msg->type == SKSE::MessagingInterface::kInputLoaded) {
			ReadBenchKeysSetting();
			RE::BSInputDeviceManager::GetSingleton()->AddEventSink(InputSink::GetSingleton());
			LogBenchKeys();
			spdlog::info(
				"[overlay] {} (scancode 0x{:X}) toggles the Likeness "
				"overlay while RaceMenu is open. Change it with "
				"\"overlayHotkey\" in Data/SKSE/Plugins/Likeness.jsonc.",
				Likeness::Core::Overlay::ConfiguredHotkeyName(),
				Likeness::Core::Overlay::HotkeyScancode());
			// Magelight UI registers its mods here (Lifecast measured the
			// moment); the pick between frameworks waits for kDataLoaded.
			Likeness::Core::Overlay::StartMagelight();
		} else if (a_msg->type == SKSE::MessagingInterface::kDataLoaded) {
			Likeness::Core::Overlay::ChooseBackend();
			// Fase 6: close the overlay when RaceSexMenu closes underneath
			// it. UI singleton is safe to touch at kDataLoaded.
			Likeness::Core::Overlay::InstallMenuSink();
			// The plugin API becomes usable: callers waiting on
			// LikenessIsReady() are told, and the apiSelfTest probe runs.
			Likeness::Api::OnDataLoaded();
			// Fase 1: dump automatico do catalogo assim que todos os forms
			// estao carregados. A secao BodyMorph pode sair vazia aqui (a
			// tabela de nomes so popula com save carregado) - o re-dump por
			// hotkey cobre esse caso.
			Likeness::Core::Catalog::Dump(GetSkeeInterfaceMap());
		}
	}
}

// SKSEPluginLoad is the modern CommonLibSSE-NG entry point. The version
// declaration (SKSEPlugin_Version) is in PluginDeclaration.cpp.
SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	if (!Likeness::Core::Log::Init()) {
		SKSE::stl::report_and_fail("SKSE log directory not provided.");
	}

	// a_log = false: SKSE::Init com o default (true) re-inicializa o logging
	// por conta propria (log::init() da CommonLibSSE-NG), sobrescrevendo o
	// logger que Log::Init() acabou de configurar - nivel cai de trace para
	// info em release e o pattern muda. Descoberto pelo skyrim-log-analyzer
	// na verificacao do T003 (o log real saiu no pattern da lib, nao no
	// nosso). D007.
	SKSE::Init(a_skse, false);

	spdlog::info("{} v{} loaded successfully.",
		Likeness::Version::kProjectName, Likeness::Version::kString);
	if (!SKSE::GetMessagingInterface()->RegisterListener(OnMessage)) {
		spdlog::error("Failed to register the SKSE message listener.");
		return false;
	}

	spdlog::info("Message listener registered.");
	// The plugin API listeners are registered at kPostLoad (D108).
	Likeness::Api::RememberLoadInterface(a_skse);

	return true;
}
