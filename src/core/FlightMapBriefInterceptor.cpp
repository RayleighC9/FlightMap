/*
 *   FlightMap - X-Plane 12 Standalone Electronic Flight Bag
 *   Copyright (C) 2024-2026 FlightMap Contributors
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
/*
 *   FlightMap - X-Plane 12 Standalone Electronic Flight Bag
 *   RayleighBrief request interception via in-process WinHTTP IAT hooks (Windows).
 */

#include "core/FlightMapBriefInterceptor.h"
#include "core/Log.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <tlhelp32.h>

namespace flightmap {
namespace {

using WinHttpConnectFn = HINTERNET (WINAPI *)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
using WinHttpOpenRequestFn = HINTERNET (WINAPI *)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);

std::atomic<bool> g_enabled{false};
std::atomic<int> g_port{15000};
std::mutex g_origMutex;
WinHttpConnectFn g_origConnect = nullptr;
WinHttpOpenRequestFn g_origOpenRequest = nullptr;
std::mutex g_redirectMutex;
std::unordered_set<HINTERNET> g_redirected;

bool endsWithNoCase(const char* s, const char* suffix) {
    if (!s || !suffix) return false;
    size_t ls = std::strlen(s);
    size_t lf = std::strlen(suffix);
    if (ls < lf) return false;
    s += ls - lf;
    for (size_t i = 0; i < lf; ++i) {
        char a = s[i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

bool isRayleighBriefHost(LPCWSTR host) {
    if (!host || !host[0]) return false;
    wchar_t buf[128] = {};
    int n = 0;
    for (; host[n] && n < 127; ++n) {
        wchar_t c = host[n];
        if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
        buf[n] = c;
    }
    buf[n] = 0;
    const wchar_t* h = buf;
    if (std::wcsncmp(h, L"www.", 4) == 0) h += 4;
    // Only intercept the web/API OFP host. api.simbrief.com carries the
    // performance calculations and Navigraph v2 endpoints, which must reach
    // the real service instead of the local OFP response.
    return std::wcscmp(h, L"simbrief.com") == 0;
}

bool containsNoCase(const wchar_t* hay, const wchar_t* needle) {
    if (!hay || !needle || !needle[0]) return false;
    auto lowerW = [](wchar_t c) -> wchar_t {
        return (c >= L'A' && c <= L'Z') ? (wchar_t)(c - L'A' + L'a') : c;
    };
    for (const wchar_t* p = hay; *p; ++p) {
        const wchar_t* q = needle;
        const wchar_t* r = p;
        while (*q && *r && lowerW(*r) == lowerW(*q)) {
            ++q;
            ++r;
        }
        if (!*q) return true;
    }
    return false;
}

void ensureOriginalPointers() {
    if (g_origConnect && g_origOpenRequest) return;
    std::lock_guard<std::mutex> lock(g_origMutex);
    if (g_origConnect && g_origOpenRequest) return;
    HMODULE h = GetModuleHandleW(L"winhttp.dll");
    if (!h) h = LoadLibraryW(L"winhttp.dll");
    if (!h) return;
    if (!g_origConnect) g_origConnect = (WinHttpConnectFn)GetProcAddress(h, "WinHttpConnect");
    if (!g_origOpenRequest) g_origOpenRequest = (WinHttpOpenRequestFn)GetProcAddress(h, "WinHttpOpenRequest");
}

HINTERNET WINAPI HookWinHttpConnect(HINTERNET hSession, LPCWSTR pswzServerName,
                                    INTERNET_PORT nServerPort, DWORD dwReserved) {
    ensureOriginalPointers();
    if (!g_origConnect) return nullptr;
    if (g_enabled.load() && isRayleighBriefHost(pswzServerName)) {
        int port = g_port.load();
        HINTERNET h = g_origConnect(hSession, L"127.0.0.1", (INTERNET_PORT)port, dwReserved);
        if (h) {
            std::lock_guard<std::mutex> lock(g_redirectMutex);
            g_redirected.insert(h);
            FM_LOG("RayleighBrief intercept: redirected RayleighBrief HTTPS connection to local port %d", port);
        }
        return h;
    }
    return g_origConnect(hSession, pswzServerName, nServerPort, dwReserved);
}

HINTERNET WINAPI HookWinHttpOpenRequest(HINTERNET hConnect, LPCWSTR pwszVerb, LPCWSTR pwszObjectName,
                                        LPCWSTR pwszVersion, LPCWSTR pwszReferrer,
                                        LPCWSTR *ppwszAcceptTypes, DWORD dwFlags) {
    ensureOriginalPointers();
    if (!g_origOpenRequest) return nullptr;
    bool redirected = false;
    {
        std::lock_guard<std::mutex> lock(g_redirectMutex);
        redirected = g_redirected.find(hConnect) != g_redirected.end();
    }
    if (redirected) {
        const wchar_t* target = (containsNoCase(pwszObjectName, L"json=1") ||
                                 containsNoCase(pwszObjectName, L"json=true"))
                                    ? L"/api/rayleighbrief/ofp.json"
                                    : L"/api/rayleighbrief/ofp.xml";
        return g_origOpenRequest(hConnect, pwszVerb, target, pwszVersion,
                                 pwszReferrer, ppwszAcceptTypes, dwFlags & ~WINHTTP_FLAG_SECURE);
    }
    return g_origOpenRequest(hConnect, pwszVerb, pwszObjectName, pwszVersion,
                             pwszReferrer, ppwszAcceptTypes, dwFlags);
}

void patchModuleIAT(HMODULE mod) {
    if (!mod) return;
    auto* dos = (IMAGE_DOS_HEADER*)mod;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = (IMAGE_NT_HEADERS*)((BYTE*)mod + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return;
    auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)((BYTE*)mod + dir.VirtualAddress);
    for (; imp->Name; ++imp) {
        const char* dllName = (const char*)((BYTE*)mod + imp->Name);
        if (!endsWithNoCase(dllName, "winhttp.dll")) continue;
        auto* origThunk = (IMAGE_THUNK_DATA*)((BYTE*)mod +
            (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        auto* iatThunk = (IMAGE_THUNK_DATA*)((BYTE*)mod + imp->FirstThunk);
        for (int i = 0; origThunk[i].u1.AddressOfData; ++i) {
            if (IMAGE_SNAP_BY_ORDINAL(origThunk[i].u1.Ordinal)) continue;
            auto* importName = (IMAGE_IMPORT_BY_NAME*)((BYTE*)mod + origThunk[i].u1.AddressOfData);
            const char* name = (const char*)importName->Name;
            void* hook = nullptr;
            if (std::strcmp(name, "WinHttpConnect") == 0) hook = (void*)&HookWinHttpConnect;
            else if (std::strcmp(name, "WinHttpOpenRequest") == 0) hook = (void*)&HookWinHttpOpenRequest;
            if (!hook) continue;
            void** slot = (void**)&iatThunk[i].u1.Function;
            if (*slot == hook) continue;
            DWORD oldProtect = 0;
            if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProtect)) {
                *slot = hook;
                VirtualProtect(slot, sizeof(void*), oldProtect, &oldProtect);
                FM_LOG("RayleighBrief intercept: patched WinHTTP IAT entry %s", name);
            }
        }
    }
}

void scanAndPatch() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me)) {
        do {
            patchModuleIAT((HMODULE)me.modBaseAddr);
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
}

} // namespace

void rayleighBriefInterceptSetEnabled(bool enabled) {
    g_enabled.store(enabled);
    if (enabled) {
        ensureOriginalPointers();
        scanAndPatch();
    }
}

bool rayleighBriefInterceptEnabled() {
    return g_enabled.load();
}

void rayleighBriefInterceptSetPort(int port) {
    if (port > 0 && port <= 65535) g_port.store(port);
}

void rayleighBriefInterceptTick() {
    if (!g_enabled.load()) return;
    static std::chrono::steady_clock::time_point lastScan =
        std::chrono::steady_clock::now() - std::chrono::seconds(10);
    auto now = std::chrono::steady_clock::now();
    if (now - lastScan < std::chrono::seconds(3)) return;
    lastScan = now;
    ensureOriginalPointers();
    scanAndPatch();
}

} // namespace flightmap

#else

namespace flightmap {
void rayleighBriefInterceptSetEnabled(bool) {}
bool rayleighBriefInterceptEnabled() { return false; }
void rayleighBriefInterceptSetPort(int) {}
void rayleighBriefInterceptTick() {}
} // namespace flightmap

#endif
