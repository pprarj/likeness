#include "LlmTransport.h"

#include <format>
#include <vector>

#include <Windows.h>
#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

namespace Likeness::LlmTransport
{
    namespace
    {
        struct HandleGuard
        {
            HINTERNET handle{ nullptr };
            ~HandleGuard()
            {
                if (handle) {
                    WinHttpCloseHandle(handle);
                }
            }
        };

        [[nodiscard]] std::wstring Widen(const std::string& a_text)
        {
            if (a_text.empty()) {
                return {};
            }
            const int needed = MultiByteToWideChar(
                CP_UTF8, 0, a_text.c_str(),
                static_cast<int>(a_text.size()), nullptr, 0);
            std::wstring wide(static_cast<std::size_t>(needed), L'\0');
            MultiByteToWideChar(
                CP_UTF8, 0, a_text.c_str(),
                static_cast<int>(a_text.size()), wide.data(), needed);
            return wide;
        }

        [[nodiscard]] std::string LastErrorText(const char* a_where)
        {
            return std::format("{} failed (WinHTTP error {})",
                a_where, GetLastError());
        }
    }

    Response PostJson(const std::string& a_url,
                      const std::string& a_jsonBody,
                      const std::string& a_bearerToken,
                      std::uint32_t a_timeoutMs)
    {
        Response response;

        const std::wstring url = Widen(a_url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = static_cast<DWORD>(-1);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
            response.error = LastErrorText("WinHttpCrackUrl");
            return response;
        }
        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.dwExtraInfoLength) {
            path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        }
        const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;

        HandleGuard session;
        session.handle = WinHttpOpen(
            L"Likeness/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session.handle) {
            response.error = LastErrorText("WinHttpOpen");
            return response;
        }
        const int timeout = static_cast<int>(a_timeoutMs);
        WinHttpSetTimeouts(session.handle, timeout, timeout, timeout, timeout);

        HandleGuard connection;
        connection.handle = WinHttpConnect(
            session.handle, host.c_str(), parts.nPort, 0);
        if (!connection.handle) {
            response.error = LastErrorText("WinHttpConnect");
            return response;
        }

        HandleGuard request;
        request.handle = WinHttpOpenRequest(
            connection.handle, L"POST", path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            secure ? WINHTTP_FLAG_SECURE : 0);
        if (!request.handle) {
            response.error = LastErrorText("WinHttpOpenRequest");
            return response;
        }

        std::wstring headers = L"Content-Type: application/json\r\n";
        if (!a_bearerToken.empty()) {
            headers += L"Authorization: Bearer " + Widen(a_bearerToken) + L"\r\n";
        }

        if (!WinHttpSendRequest(request.handle,
                headers.c_str(), static_cast<DWORD>(-1),
                const_cast<char*>(a_jsonBody.data()),
                static_cast<DWORD>(a_jsonBody.size()),
                static_cast<DWORD>(a_jsonBody.size()), 0)) {
            response.error = LastErrorText("WinHttpSendRequest");
            return response;
        }
        if (!WinHttpReceiveResponse(request.handle, nullptr)) {
            response.error = LastErrorText("WinHttpReceiveResponse");
            return response;
        }

        DWORD status = 0;
        DWORD statusSize = sizeof(status);
        WinHttpQueryHeaders(request.handle,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
            WINHTTP_NO_HEADER_INDEX);
        response.status = status;

        for (;;) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.handle, &available)) {
                response.error = LastErrorText("WinHttpQueryDataAvailable");
                return response;
            }
            if (available == 0) {
                break;
            }
            std::vector<char> buffer(available);
            DWORD read = 0;
            if (!WinHttpReadData(request.handle, buffer.data(), available, &read)) {
                response.error = LastErrorText("WinHttpReadData");
                return response;
            }
            response.body.append(buffer.data(), read);
        }

        if (status < 200 || status >= 300) {
            response.error = std::format("HTTP status {}", status);
            return response;
        }

        response.ok = true;
        return response;
    }
}
