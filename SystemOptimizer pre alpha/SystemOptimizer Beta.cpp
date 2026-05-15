// SystemOptimizer pre alpha
// imgui_ram_monitor.cpp
//
// Bu örnek, System Optimizer'ın üç farklı mod desteğini sunar:
// 1️⃣ Performans Modu (Oyunlar: yüksek performans, yüksek işlem önceliği, High Performance Power Plan)
// 2️⃣ Dengeli Mod (Hem oyun hem arka plan: normal işlem önceliği, Balanced Power Plan)
// 3️⃣ Güç Tasarrufu Modu (Arka plan uygulamaları: düşük işlem önceliği, Power Saver Power Plan)
//
// Ek olarak, tespit edilen oyunlar için otomatik olarak yüksek öncelik atanırken, diğer uygulamalar için
// düşük öncelik ayarlanarak "verimlilik modu" uygulanır. Uygulama yönetici ayrıcalıkları ile çalıştığında
// bu ayarları sistem genelinde uygular.

#include <windows.h>
#include <d3d11.h>
#include <tchar.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <sstream>
#include <vector>
#include <string>
#include <fstream>
#include <shlwapi.h>
#include <shellapi.h>
#include <chrono>
#include <pdh.h>
#include <algorithm>
#include <stdio.h>
#include <strsafe.h>
#include <dxgi.h>
#include <comdef.h>       // _bstr_t için
#include <wbemidl.h>
#include <PowrProf.h>
#include <sddl.h>
#include <winsvc.h>
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "winmm.lib")  // zamanlayıcı hassasiyeti için

#include "imgui\imgui.h"
#include "imgui\imgui_impl_win32.h"  
#include "imgui\imgui_impl_dx11.h"
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

#pragma comment(lib, "PowrProf.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "pdh.lib")

// Varsayılan FPS (kullanıcı tarafından ayarlanacak)
#define DEFAULT_FPS 60
#define TIMER_ID_RENDER 1

// Yönetici ayrıcalıklarını kontrol eden fonksiyonlar
BOOL IsRunningAsAdmin()
{
    BOOL isAdmin = FALSE;
    PSID adminGroup = NULL;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&ntAuthority, 2,
        SECURITY_BUILTIN_DOMAIN_RID,
        DOMAIN_ALIAS_RID_ADMINS,
        0, 0, 0, 0, 0, 0,
        &adminGroup))
    {
        CheckTokenMembership(NULL, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin;
}

BOOL RelaunchAsAdmin()
{
    SHELLEXECUTEINFO sei = { sizeof(sei) };
    sei.lpVerb = _T("runas");
    sei.lpFile = _T("SystemOptimizer Beta.exe"); // Uygulamanızın exe ismi
    sei.hwnd = NULL;
    sei.nShow = SW_NORMAL;
    return ShellExecuteEx(&sei);
}

// Yardımcı: Ekran yenileme hızını HDC üzerinden alma (swap chain için)
int GetMonitorRefreshRate(HWND hWnd)
{
    HDC hdc = GetDC(hWnd);
    int refreshRate = GetDeviceCaps(hdc, VREFRESH);
    ReleaseDC(hWnd, hdc);
    return refreshRate;
}

// Yeni: Optimizer modlarını tanımlayan enum
enum class OptimizerMode {
    Performance,
    Balanced,
    PowerSaving
};

// ---------------------
// Uygulama Ayarları (FPS Limiti ve mod eklenmiş)
// ---------------------
struct AppSettings {
    int optimizeFrequency = 20;         // (dakika)
    int autoCleanThreshold = 75;        // (%)
    bool autoOptimizeEnabled = false;
    bool useFrequency = true;
    bool useThreshold = true;
    int optimizationAggressiveness = 50;  // (0-100)
    int userFPS = DEFAULT_FPS;            // Kullanıcının belirlediği FPS limiti
    OptimizerMode mode = OptimizerMode::Balanced; // Varsayılan mod
    bool protectSecurityServices = false;
    std::vector<std::wstring> excludedApps;
};

AppSettings settings;
ULONGLONG lastAutoOptTime = GetTickCount64();

// Global pencere handle'ı (timer ayarlamak için)
HWND g_hWnd = nullptr;

// ---------------------
// DirectX Global Değişkenleri
// ---------------------
ID3D11Device* g_pd3dDevice = nullptr;
ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
IDXGISwapChain* g_pSwapChain = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;

// ---------------------
// Tray Icon Global Değişkenleri
// ---------------------
#define WM_TRAYICON (WM_USER + 1)
NOTIFYICONDATA g_TrayIconData = { 0 };
bool g_TrayIconVisible = false;
bool g_WindowHidden = false; // Pencere gizliyken render yapılmasın

// ---------------------
// CPU Kullanımı İçin PDH Değişkenleri
// ---------------------
PDH_HQUERY    cpuQuery;
PDH_HCOUNTER  cpuTotal;
volatile float g_CPUUsage = 0.0f;
volatile bool  g_CPUThreadRunning = true;

// ---------------------
// Fonksiyon Prototipleri
// ---------------------
bool InitializeCPUUsage();
DWORD WINAPI CPUUsageThread(LPVOID lpParam);
std::string GetCPUFrequency();
std::string GetCPUInfo();
std::string GetAllGPUInfo();
std::string GetRAMInfo();
std::string GetRAMSpeedInfo();
std::string GetDiskDriveInfo();
std::string GetMotherboardInfo();
std::string GetCPUName();
void DetectGamesAndExclude();
void OptimizeRAM();
void AddExcludedApp(const std::wstring& appPath);
void RemoveExcludedApp(int index);
void ValidateAndSetDefaults();
void SaveSettings();
void LoadSettings();
std::string WStringToString(const std::wstring& wstr);
std::wstring StringToWString(const std::string& str);
bool CreateDeviceD3D(HWND hWnd);
void CreateRenderTarget();
void CleanupRenderTarget();
void CleanupDeviceD3D();
void RenderFrame();
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
void ApplyHardwareSettingsForMode();
void UpdateProcessPriorities(); // Yeni: Süreç önceliklerini güncelle

// ---------------------
// LogError Fonksiyonları
// ---------------------
void LogError(const std::string& message)
{
    std::ofstream logFile("error_log.txt", std::ios::app);
    if (logFile.is_open())
    {
        logFile << "[ERROR] " << message << std::endl;
        logFile.close();
    }
}

void LogError(const std::wstring& wmessage)
{
    std::string message = WStringToString(wmessage);
    LogError(message);
}

// ---------------------
// String Dönüşüm Fonksiyonları
// ---------------------
std::string WStringToString(const std::wstring& wstr)
{
    if (wstr.empty())
        return std::string();
    int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), (int)wstr.size(), nullptr, 0, nullptr, nullptr);
    std::string str(sizeNeeded, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), (int)wstr.size(), &str[0], sizeNeeded, nullptr, nullptr);
    return str;
}

std::wstring StringToWString(const std::string& str)
{
    if (str.empty())
        return std::wstring();
    int sizeNeeded = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), nullptr, 0);
    std::wstring wstr(sizeNeeded, 0);
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), &wstr[0], sizeNeeded);
    return wstr;
}

// ---------------------
// CPU Kullanımı Fonksiyonları
// ---------------------
bool InitializeCPUUsage()
{
    PDH_STATUS status = PdhOpenQuery(NULL, 0, &cpuQuery);
    if (status != ERROR_SUCCESS)
        return false;
    status = PdhAddEnglishCounter(cpuQuery, L"\\Processor(_Total)\\% Processor Time", 0, &cpuTotal);
    if (status != ERROR_SUCCESS)
        return false;
    status = PdhCollectQueryData(cpuQuery);
    if (status != ERROR_SUCCESS)
        return false;
    return true;
}

DWORD WINAPI CPUUsageThread(LPVOID lpParam)
{
    while (g_CPUThreadRunning)
    {
        PDH_STATUS status = PdhCollectQueryData(cpuQuery);
        if (status == ERROR_SUCCESS)
        {
            PDH_FMT_COUNTERVALUE counterVal;
            status = PdhGetFormattedCounterValue(cpuTotal, PDH_FMT_DOUBLE, NULL, &counterVal);
            if (status == ERROR_SUCCESS)
            {
                g_CPUUsage = static_cast<float>(counterVal.doubleValue);
            }
        }
        Sleep(1000);
    }
    return 0;
}

// ---------------------
// Sistem Donanım Bilgileri Fonksiyonları
// ---------------------
std::string GetCPUFrequency()
{
    HKEY hKey;
    DWORD bufferSize = sizeof(DWORD);
    DWORD mhz = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        RegQueryValueExA(hKey, "~MHz", NULL, NULL, (LPBYTE)&mhz, &bufferSize);
        RegCloseKey(hKey);
    }
    double ghz = mhz / 1000.0;
    char buf[64];
    sprintf_s(buf, "%.2f GHz", ghz);
    return std::string(buf);
}

std::string GetCPUName()
{
    std::string cpuName = "Bilinmiyor";
    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr))
    {
        hr = CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
        if (SUCCEEDED(hr))
        {
            IWbemLocator* pLoc = NULL;
            hr = CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER,
                IID_IWbemLocator, (LPVOID*)&pLoc);
            if (SUCCEEDED(hr))
            {
                IWbemServices* pSvc = NULL;
                hr = pLoc->ConnectServer(_bstr_t(L"ROOT\\CIMV2"), NULL, NULL, 0, NULL, 0, 0, &pSvc);
                if (SUCCEEDED(hr))
                {
                    IEnumWbemClassObject* pEnumerator = NULL;
                    hr = pSvc->ExecQuery(_bstr_t(L"WQL"),
                        _bstr_t(L"SELECT Name FROM Win32_Processor"),
                        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                        NULL, &pEnumerator);
                    if (SUCCEEDED(hr))
                    {
                        IWbemClassObject* pObj = NULL;
                        ULONG uReturn = 0;
                        if (pEnumerator)
                        {
                            hr = pEnumerator->Next(WBEM_INFINITE, 1, &pObj, &uReturn);
                            if (uReturn != 0 && pObj)
                            {
                                VARIANT vtName;
                                VariantInit(&vtName);
                                hr = pObj->Get(L"Name", 0, &vtName, 0, 0);
                                if (SUCCEEDED(hr) && (vtName.vt == VT_BSTR))
                                {
                                    cpuName = WStringToString(vtName.bstrVal);
                                }
                                VariantClear(&vtName);
                                pObj->Release();
                            }
                        }
                        if (pEnumerator) pEnumerator->Release();
                    }
                    pSvc->Release();
                }
                pLoc->Release();
            }
        }
        CoUninitialize();
    }
    return cpuName;
}

std::string GetCPUInfo()
{
    SYSTEM_INFO sysInfo;
    GetSystemInfo(&sysInfo);
    int cores = sysInfo.dwNumberOfProcessors;
    std::string freq = GetCPUFrequency();
    std::string name = GetCPUName();
    char buf[256];
    sprintf_s(buf, "CPU: %s\nCekirdek: %d - Temel Frekans: %s", name.c_str(), cores, freq.c_str());
    return std::string(buf);
}

std::string GetAllGPUInfo()
{
    std::string result;
    IDXGIFactory* pFactory = nullptr;
    if (FAILED(CreateDXGIFactory(__uuidof(IDXGIFactory), (void**)&pFactory)))
        return "GPU bilgisi bulunamadi";
    UINT i = 0;
    IDXGIAdapter* pAdapter = nullptr;
    while (pFactory->EnumAdapters(i, &pAdapter) != DXGI_ERROR_NOT_FOUND)
    {
        DXGI_ADAPTER_DESC desc;
        pAdapter->GetDesc(&desc);
        char adapterName[128] = { 0 };
        size_t converted = 0;
        wcstombs_s(&converted, adapterName, desc.Description, sizeof(adapterName));
        result += "GPU " + std::to_string(i) + ": " + std::string(adapterName) + "\n";
        pAdapter->Release();
        i++;
    }
    pFactory->Release();
    return result;
}

std::string GetRAMInfo()
{
    MEMORYSTATUSEX memInfo;
    memInfo.dwLength = sizeof(memInfo);
    if (!GlobalMemoryStatusEx(&memInfo))
        return "RAM bilgisi bulunamadi";
    double totalGB = memInfo.ullTotalPhys / (1024.0 * 1024.0 * 1024.0);
    char buf[128];
    sprintf_s(buf, "Toplam RAM: %.2f GB", totalGB);
    return std::string(buf);
}

std::string GetRAMSpeedInfo()
{
    std::string result;
    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    if (FAILED(hr))
        return "RAM hızı bilgisi bulunamadi";
    hr = CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
        RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
    if (FAILED(hr))
    {
        CoUninitialize();
        return "RAM hızı bilgisi bulunamadi";
    }
    IWbemLocator* pLoc = NULL;
    hr = CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER,
        IID_IWbemLocator, (LPVOID*)&pLoc);
    if (FAILED(hr))
    {
        CoUninitialize();
        return "RAM hızı bilgisi bulunamadi";
    }
    IWbemServices* pSvc = NULL;
    hr = pLoc->ConnectServer(_bstr_t(L"ROOT\\CIMV2"), NULL, NULL, 0, NULL, 0, 0, &pSvc);
    if (FAILED(hr))
    {
        pLoc->Release();
        CoUninitialize();
        return "RAM hızı bilgisi bulunamadi";
    }
    hr = CoSetProxyBlanket(pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
        RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    if (FAILED(hr))
    {
        pSvc->Release();
        pLoc->Release();
        CoUninitialize();
        return "RAM hızı bilgisi bulunamadi";
    }
    IEnumWbemClassObject* pEnumerator = NULL;
    hr = pSvc->ExecQuery(_bstr_t(L"WQL"),
        _bstr_t(L"SELECT Speed FROM Win32_PhysicalMemory"),
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        NULL, &pEnumerator);
    if (SUCCEEDED(hr))
    {
        IWbemClassObject* pObj = NULL;
        ULONG uReturn = 0;
        int count = 0;
        int totalSpeed = 0;
        while (pEnumerator)
        {
            hr = pEnumerator->Next(WBEM_INFINITE, 1, &pObj, &uReturn);
            if (0 == uReturn)
                break;
            VARIANT vtSpeed;
            VariantInit(&vtSpeed);
            hr = pObj->Get(L"Speed", 0, &vtSpeed, 0, 0);
            if (SUCCEEDED(hr) && (vtSpeed.vt != VT_NULL && vtSpeed.vt != VT_EMPTY))
            {
                int speed = vtSpeed.intVal; // MHz
                totalSpeed += speed;
                count++;
            }
            VariantClear(&vtSpeed);
            pObj->Release();
        }
        if (count > 0)
        {
            double avgSpeed = totalSpeed / (double)count;
            char buf[128];
            sprintf_s(buf, "RAM Hizi (Ortalama): %.0f MHz", avgSpeed);
            result = buf;
        }
        else
            result = "RAM Hizi bilgisi bulunamadi";
    }
    if (pEnumerator) pEnumerator->Release();
    pSvc->Release();
    pLoc->Release();
    CoUninitialize();
    return result;
}

std::string GetDiskDriveInfo()
{
    std::string result;
    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    if (FAILED(hr))
        return "Disk bilgisi bulunamadi";
    hr = CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
        RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
    if (FAILED(hr))
    {
        CoUninitialize();
        return "Disk bilgisi bulunamadi";
    }
    IWbemLocator* pLoc = NULL;
    hr = CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER,
        IID_IWbemLocator, (LPVOID*)&pLoc);
    if (FAILED(hr))
    {
        CoUninitialize();
        return "Disk bilgisi bulunamadi";
    }
    IWbemServices* pSvc = NULL;
    hr = pLoc->ConnectServer(_bstr_t(L"ROOT\\CIMV2"), NULL, NULL, 0, NULL, 0, 0, &pSvc);
    if (FAILED(hr))
    {
        pLoc->Release();
        CoUninitialize();
        return "Disk bilgisi bulunamadi";
    }
    hr = CoSetProxyBlanket(pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
        RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    if (FAILED(hr))
    {
        pSvc->Release();
        pLoc->Release();
        CoUninitialize();
        return "Disk bilgisi bulunamadi";
    }
    IEnumWbemClassObject* pEnumerator = NULL;
    hr = pSvc->ExecQuery(_bstr_t(L"WQL"),
        _bstr_t(L"SELECT Model, Size FROM Win32_DiskDrive"),
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        NULL, &pEnumerator);
    if (SUCCEEDED(hr))
    {
        IWbemClassObject* pObj = NULL;
        ULONG uReturn = 0;
        while (pEnumerator)
        {
            hr = pEnumerator->Next(WBEM_INFINITE, 1, &pObj, &uReturn);
            if (0 == uReturn)
                break;
            VARIANT vtModel, vtSize;
            VariantInit(&vtModel);
            VariantInit(&vtSize);
            pObj->Get(L"Model", 0, &vtModel, 0, 0);
            pObj->Get(L"Size", 0, &vtSize, 0, 0);
            if (SUCCEEDED(hr) && vtModel.vt == VT_BSTR && vtSize.vt != VT_NULL && vtSize.vt != VT_EMPTY)
            {
                char modelBuffer[256] = { 0 };
                size_t conv = 0;
                wcstombs_s(&conv, modelBuffer, vtModel.bstrVal, sizeof(modelBuffer));
                ULONGLONG sizeBytes = _wtoi64(vtSize.bstrVal);
                double sizeGB = sizeBytes / (1024.0 * 1024.0 * 1024.0);
                char diskBuf[256];
                sprintf_s(diskBuf, "Disk: %s - Boyut: %.2f GB", modelBuffer, sizeGB);
                result += diskBuf;
                result += "\n";
            }
            VariantClear(&vtModel);
            VariantClear(&vtSize);
            pObj->Release();
        }
    }
    if (pEnumerator) pEnumerator->Release();
    pSvc->Release();
    pLoc->Release();
    CoUninitialize();
    return result;
}

std::string GetMotherboardInfo()
{
    std::string result;
    HRESULT hr = CoInitializeEx(0, COINIT_MULTITHREADED);
    if (FAILED(hr))
        return "Anakart bilgisi bulunamadi";
    hr = CoInitializeSecurity(NULL, -1, NULL, NULL, RPC_C_AUTHN_LEVEL_DEFAULT,
        RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE, NULL);
    if (FAILED(hr))
    {
        CoUninitialize();
        return "Anakart bilgisi bulunamadi";
    }
    IWbemLocator* pLoc = NULL;
    hr = CoCreateInstance(CLSID_WbemLocator, 0, CLSCTX_INPROC_SERVER,
        IID_IWbemLocator, (LPVOID*)&pLoc);
    if (FAILED(hr))
    {
        CoUninitialize();
        return "Anakart bilgisi bulunamadi";
    }
    IWbemServices* pSvc = NULL;
    hr = pLoc->ConnectServer(_bstr_t(L"ROOT\\CIMV2"), NULL, NULL, 0, NULL, 0, 0, &pSvc);
    if (FAILED(hr))
    {
        pLoc->Release();
        CoUninitialize();
        return "Anakart bilgisi bulunamadi";
    }
    hr = CoSetProxyBlanket(pSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, NULL,
        RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, NULL, EOAC_NONE);
    if (FAILED(hr))
    {
        pSvc->Release();
        pLoc->Release();
        CoUninitialize();
        return "Anakart bilgisi bulunamadi";
    }
    IEnumWbemClassObject* pEnumerator = NULL;
    hr = pSvc->ExecQuery(_bstr_t(L"WQL"),
        _bstr_t(L"SELECT Manufacturer, Product FROM Win32_BaseBoard"),
        WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
        NULL, &pEnumerator);
    if (SUCCEEDED(hr))
    {
        IWbemClassObject* pObj = NULL;
        ULONG uReturn = 0;
        if (pEnumerator)
        {
            hr = pEnumerator->Next(WBEM_INFINITE, 1, &pObj, &uReturn);
            if (uReturn != 0)
            {
                VARIANT vtManu, vtProd;
                VariantInit(&vtManu);
                VariantInit(&vtProd);
                pObj->Get(L"Manufacturer", 0, &vtManu, 0, 0);
                pObj->Get(L"Product", 0, &vtProd, 0, 0);
                char manu[128] = { 0 }, prod[128] = { 0 };
                size_t conv = 0;
                wcstombs_s(&conv, manu, vtManu.bstrVal, sizeof(manu));
                wcstombs_s(&conv, prod, vtProd.bstrVal, sizeof(prod));
                result = "Anakart: " + std::string(manu) + " " + std::string(prod);
                VariantClear(&vtManu);
                VariantClear(&vtProd);
                pObj->Release();
            }
        }
    }
    if (pEnumerator) pEnumerator->Release();
    pSvc->Release();
    pLoc->Release();
    CoUninitialize();
    return result;
}

// ---------------------
// Oyun Algılama ve Hariç Tutma Fonksiyonu
// ---------------------
void DetectGamesAndExclude()
{
    std::vector<std::wstring> knownGames = {
        L"doom", L"quake", L"cs2", L"fortnite", L"overwatch", L"minecraft", L"valorant",
        L"pubg", L"apex", L"league", L"lol", L"warcraft", L"starcraft", L"diablo",
        L"hearthstone", L"call of duty", L"battlefield", L"pcbs2"
    };

    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
        return;

    PROCESSENTRY32 pe;
    pe.dwSize = sizeof(PROCESSENTRY32);
    if (Process32First(hSnapshot, &pe))
    {
        do
        {
            std::wstring processName = pe.szExeFile;
            std::wstring processNameLower = processName;
            std::transform(processNameLower.begin(), processNameLower.end(), processNameLower.begin(), towlower);

            for (const auto& gameName : knownGames)
            {
                if (processNameLower.find(gameName) != std::wstring::npos)
                {
                    bool alreadyExcluded = false;
                    for (const auto& excluded : settings.excludedApps)
                    {
                        std::wstring excludedLower = excluded;
                        std::transform(excludedLower.begin(), excludedLower.end(), excludedLower.begin(), towlower);
                        if (excludedLower.find(gameName) != std::wstring::npos)
                        {
                            alreadyExcluded = true;
                            break;
                        }
                    }
                    if (!alreadyExcluded)
                    {
                        settings.excludedApps.push_back(processNameLower);
                    }
                    break;
                }
            }
        } while (Process32Next(hSnapshot, &pe));
    }
    CloseHandle(hSnapshot);
}
// ---------------------
// Windows servislerinin optimizasyonu
// ---------------------
bool StopServiceByName(const wchar_t* serviceName)
{
    SC_HANDLE scm = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!scm) return false;

    SC_HANDLE svc = OpenService(scm, serviceName, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc)
    {
        CloseServiceHandle(scm);
        return false;
    }

    SERVICE_STATUS status = {};
    BOOL result = ControlService(svc, SERVICE_CONTROL_STOP, &status);
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return result == TRUE;
}

bool StartServiceByName(const wchar_t* serviceName)
{
    SC_HANDLE scm = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
    if (!scm) return false;

    SC_HANDLE svc = OpenService(scm, serviceName, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc)
    {
        CloseServiceHandle(scm);
        return false;
    }

    BOOL result = StartService(svc, 0, NULL);
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return result == TRUE;
}

// ---------------------
// Süreç Önceliklerini Güncelleyen Fonksiyon (Ek Özellik)
// ---------------------
void UpdateProcessPriorities()
{
    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
        return;

    PROCESSENTRY32 pe;
    pe.dwSize = sizeof(pe);
    std::vector<std::wstring> knownGames = {
        L"doom", L"quake", L"cs2", L"fortnite", L"overwatch", L"minecraft", L"valorant",
        L"pubg", L"apex", L"league", L"lol", L"warcraft", L"starcraft", L"diablo",
        L"hearthstone", L"call of duty", L"battlefield", L"pcbs2"
    };

    if (Process32First(hSnapshot, &pe))
    {
        do {
            std::wstring procName = pe.szExeFile;
            std::wstring procNameLower = procName;
            std::transform(procNameLower.begin(), procNameLower.end(), procNameLower.begin(), towlower);
            bool isGame = false;
            for (const auto& game : knownGames)
            {
                if (procNameLower.find(game) != std::wstring::npos)
                {
                    isGame = true;
                    break;
                }
            }
            HANDLE hProcess = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pe.th32ProcessID);
            if (hProcess)
            {
                if (isGame)
                {
                    // Oyunlar için yüksek öncelik
                    SetPriorityClass(hProcess, HIGH_PRIORITY_CLASS);
                }
                else
                {
                    // Diğer uygulamalar için düşük öncelik (örneğin BELOW_NORMAL)
                    SetPriorityClass(hProcess, BELOW_NORMAL_PRIORITY_CLASS);
                }
                CloseHandle(hProcess);
            }
        } while (Process32Next(hSnapshot, &pe));
    }
    CloseHandle(hSnapshot);
}

// ---------------------
// OptimizeRAM Fonksiyonu
// ---------------------
void OptimizeRAM()
{
    if (g_WindowHidden)
    {
        g_TrayIconData.uFlags = NIF_INFO;
        lstrcpy(g_TrayIconData.szInfo, _T("RAM optimizasyonu baslatildi."));
        lstrcpy(g_TrayIconData.szInfoTitle, _T("SistemOptimizer"));
        Shell_NotifyIcon(NIM_MODIFY, &g_TrayIconData);
    }

    HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnapshot == INVALID_HANDLE_VALUE)
    {
        LogError("Islem anlik goruntusu alinamadi.");
        MessageBox(nullptr, _T("Islem anlik goruntusu alinamadi."), _T("Hata"), MB_ICONERROR);
        return;
    }

    PROCESSENTRY32 pe;
    pe.dwSize = sizeof(PROCESSENTRY32);
    if (Process32First(hSnapshot, &pe))
    {
        do
        {
            std::wstring processName = pe.szExeFile;
            std::wstring processNameLower = processName;
            std::transform(processNameLower.begin(), processNameLower.end(), processNameLower.begin(), towlower);

            bool isExcluded = false;
            for (const auto& app : settings.excludedApps)
            {
                std::wstring appLower = app;
                std::transform(appLower.begin(), appLower.end(), appLower.begin(), towlower);
                if (processNameLower.find(appLower) != std::wstring::npos)
                {
                    isExcluded = true;
                    break;
                }
            }

            if (!isExcluded)
            {
                HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_QUOTA, FALSE, pe.th32ProcessID);
                if (!hProcess)
                {
                    LogError(L"Islem acilamadi: " + processName);
                    continue;
                }

                int loopCount = settings.optimizationAggressiveness / 10 + 1;
                for (int i = 0; i < loopCount; i++)
                {
                    if (!EmptyWorkingSet(hProcess))
                    {
                        LogError(L"Islem bellek temizleme basarisiz: " + processName);
                    }
                }
                CloseHandle(hProcess);
            }
        } while (Process32Next(hSnapshot, &pe));
    }
    CloseHandle(hSnapshot);
}

// ---------------------
// Haric Tutulan Uygulamayi Ekleme ve Kaldirma
// ---------------------
void AddExcludedApp(const std::wstring& appPath)
{
    bool isAbsolute = false;
    if (appPath.size() > 1 && appPath[1] == L':')
        isAbsolute = true;

    if (isAbsolute && !PathFileExists(appPath.c_str()))
    {
        LogError(L"Gecersiz uygulama yolu: " + appPath);
        MessageBox(nullptr, _T("Gecersiz uygulama yolu."), _T("Hata"), MB_ICONERROR);
        return;
    }

    LPCWSTR fileNamePtr = PathFindFileName(appPath.c_str());
    std::wstring fileName = fileNamePtr;
    std::wstring lowerFileName = fileName;
    std::transform(lowerFileName.begin(), lowerFileName.end(), lowerFileName.begin(), towlower);

    if (lowerFileName.size() < 4 || lowerFileName.substr(lowerFileName.size() - 4) != L".exe")
    {
        LogError(L"Gecersiz uygulama yolu: " + appPath);
        MessageBox(nullptr, _T("Gecersiz uygulama yolu. Uygulama yolu .exe uzantili olmalidir."), _T("Hata"), MB_ICONERROR);
        return;
    }

    settings.excludedApps.push_back(lowerFileName);
}

void RemoveExcludedApp(int index)
{
    if (index < 0 || index >= static_cast<int>(settings.excludedApps.size()))
    {
        LogError("Gecersiz indeks: " + std::to_string(index));
        MessageBox(nullptr, _T("Gecersiz indeks."), _T("Hata"), MB_ICONERROR);
        return;
    }
    settings.excludedApps.erase(settings.excludedApps.begin() + index);
}

// ---------------------
// Ayar Kontrol ve Kaydetme Fonksiyonları
// ---------------------
void ValidateAndSetDefaults()
{
    if (settings.optimizeFrequency <= 0)
    {
        settings.optimizeFrequency = 20;
        LogError("Optimizasyon sikligi gecersiz. Varsayilan deger (20) set.");
        MessageBox(nullptr, _T("Siklik degeri 0 veya daha az olamaz. Varsayilan deger (20) set."), _T("Gecersiz Deger"), MB_ICONWARNING);
    }
    if (settings.autoCleanThreshold <= 0 || settings.autoCleanThreshold > 100)
    {
        settings.autoCleanThreshold = 75;
        LogError("Temizleme esigi gecersiz. Varsayilan deger (75) set.");
        MessageBox(nullptr, _T("Esik degeri 0-100 arasinda olmalidir. Varsayilan deger (75) set."), _T("Gecersiz Deger"), MB_ICONWARNING);
    }
    if (settings.optimizationAggressiveness < 0 || settings.optimizationAggressiveness > 100)
    {
        settings.optimizationAggressiveness = 50;
        LogError("Optimizasyon agresifligi gecersiz. Varsayilan deger (50) set.");
        MessageBox(nullptr, _T("Agresiflik degeri 0-100 arasinda olmalidir. Varsayilan deger (50) set."), _T("Gecersiz Deger"), MB_ICONWARNING);
    }
    SaveSettings();
}

void SaveSettings()
{
    std::ofstream file("settings.ini");
    if (!file.is_open())
        return;
    file << "optimizeFrequency " << settings.optimizeFrequency << "\n";
    file << "autoCleanThreshold " << settings.autoCleanThreshold << "\n";
    file << "autoOptimizeEnabled " << settings.autoOptimizeEnabled << "\n";
    file << "useFrequency " << settings.useFrequency << "\n";
    file << "useThreshold " << settings.useThreshold << "\n";
    file << "optimizationAggressiveness " << settings.optimizationAggressiveness << "\n";
    file << "userFPS " << settings.userFPS << "\n";
    file << "mode " << static_cast<int>(settings.mode) << "\n";
    file << "protectSecurityServices " << settings.protectSecurityServices << "\n";
    file << "excludedApps ";
    for (const auto& app : settings.excludedApps)
    {
        file << std::string(app.begin(), app.end()) << ";";
    }
    file << "\n";
    file.close();
}

void LoadSettings()
{
    std::ifstream file("settings.ini");
    if (!file.is_open())
        return;
    std::string key;
    while (file >> key)
    {
        if (key == "optimizeFrequency")
            file >> settings.optimizeFrequency;
        else if (key == "autoCleanThreshold")
            file >> settings.autoCleanThreshold;
        else if (key == "autoOptimizeEnabled")
            file >> settings.autoOptimizeEnabled;
        else if (key == "useFrequency")
            file >> settings.useFrequency;
        else if (key == "useThreshold")
            file >> settings.useThreshold;
        else if (key == "optimizationAggressiveness")
            file >> settings.optimizationAggressiveness;
        else if (key == "userFPS")
            file >> settings.userFPS;
        else if (key == "mode") {
            int modeVal;
            file >> modeVal;
            settings.mode = static_cast<OptimizerMode>(modeVal);
        }
        else if (key == "protectSecurityServices")
            file >> settings.protectSecurityServices;
        else if (key == "excludedApps")
        {
            std::string appsLine;
            std::getline(file, appsLine);
            settings.excludedApps.clear();
            std::istringstream iss(appsLine);
            std::string token;
            while (std::getline(iss, token, ';'))
            {
                if (!token.empty())
                    settings.excludedApps.push_back(StringToWString(token));
            }
        }
    }
    file.close();
}

// ---------------------
// Gerçek Sistem Ayarlarını Uygula (Güç Planı ve diğer donanım ayarları)
// ---------------------
void ApplyHardwareSettingsForMode()
{
    /// Windows güç planı GUID'leri:
    // High Performance: {8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c}
    // Balanced:         {381b4222-f694-41f0-9685-ff5bb260df2e}
    // Power Saver:      {a1841308-3541-4fab-bc81-f71556f20b4a}
    const GUID GUID_HighPerformance = { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };
    const GUID GUID_Balanced = { 0x381b4222, 0xf694, 0x41f0, { 0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e } };
    const GUID GUID_PowerSaver = { 0xa1841308, 0x3541, 0x4fab, { 0xbc, 0x81, 0xf7, 0x15, 0x6f, 0x20, 0xb4, 0x4a } };

    const GUID* targetScheme = nullptr;
    switch (settings.mode)
    {
    case OptimizerMode::Performance:
        targetScheme = &GUID_HighPerformance;
        break;
    case OptimizerMode::Balanced:
        targetScheme = &GUID_Balanced;
        break;
    case OptimizerMode::PowerSaving:
        targetScheme = &GUID_PowerSaver;
        break;
    }
    if (targetScheme)
    {
        PowerSetActiveScheme(NULL, targetScheme);
    }

    // Yönetmek istediğimiz hizmetler (örnek isimler, sisteminize göre uyarlayın)
    std::vector<std::wstring> servicesToManage = { L"WSearch", L"XboxGipService" };
    std::vector<std::wstring> securityServices = { L"wuauserv", L"WinDefend" };

    if (settings.mode == OptimizerMode::Performance && !settings.protectSecurityServices)
    {
        int res = MessageBox(g_hWnd,
            _T("Performans modunda, Windows Update ve Windows Defender hizmetleri durdurulacak.\nDevam etmek istiyor musunuz?"),
            _T("Uyarı"), MB_YESNO | MB_ICONWARNING);

        if (res == IDYES)
        {
            // Hizmetleri durdur
            StopServiceByName(L"wuauserv");
            StopServiceByName(L"WinDefend");
            StopServiceByName(L"WSearch");
            StopServiceByName(L"XboxGipService");
        }
        else
        {
            // Kullanıcı 'Hayır' dedi, modu iptal edelim:
            settings.mode = OptimizerMode::Balanced;
            // DİKKAT: Tekrar ApplyHardwareSettingsForMode çağırmayın veya
            // eğer çağıracaksanız, "mod değişmedi" kontrolü yapın.
            return; // Fonksiyondan çıkın, tekrar tetiklemeyin.
        }
    }
    else if (settings.mode == OptimizerMode::Balanced)
    {
        // Dengeli moda geçildiğinde, hizmetler yeniden başlatılsın.
        for (const auto& svc : securityServices)
        {
            StartServiceByName(svc.c_str());
        }
    }

    // Ek olarak, diğer süreçlerin önceliklerini güncelle (UpdateProcessPriorities fonksiyonu)
    UpdateProcessPriorities();
}


// ---------------------
// Süreç Önceliklerini Güncelleyen Fonksiyon (Ek Özellik)
// ---------------------


// ---------------------
// DirectX Cihaz Oluşturma ve Temizlik Fonksiyonları
// ---------------------
bool CreateDeviceD3D(HWND hWnd)
{
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    // Ekran yenileme hızını alıp swap chain'e uyguluyoruz:
    int refreshRate = GetMonitorRefreshRate(hWnd);
    sd.BufferDesc.RefreshRate.Numerator = refreshRate;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    if (D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd,
        &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext) != S_OK)
    {
        MessageBox(nullptr, _T("DirectX 11 başlatılamadı. Sisteminizin DirectX 11'i desteklediğinden emin olun."), _T("Hata"), MB_ICONERROR);
        return false;
    }
    CreateRenderTarget();
    return true;
}

void CreateRenderTarget()
{
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer)) != S_OK)
        return;
    if (g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView) != S_OK)
    {
        pBackBuffer->Release();
        return;
    }
    pBackBuffer->Release();
}

void CleanupRenderTarget()
{
    if (g_mainRenderTargetView)
    {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

void CleanupDeviceD3D()
{
    CleanupRenderTarget();
    if (g_pSwapChain)
    {
        g_pSwapChain->Release();
        g_pSwapChain = nullptr;
    }
    if (g_pd3dDeviceContext)
    {
        g_pd3dDeviceContext->Release();
        g_pd3dDeviceContext = nullptr;
    }
    if (g_pd3dDevice)
    {
        g_pd3dDevice->Release();
        g_pd3dDevice = nullptr;
    }
}

// ---------------------
// RenderFrame Fonksiyonu
// ---------------------
void RenderFrame()
{
    if (g_WindowHidden)
        return; // Pencere gizliyse render atlanır

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    // Ana pencere: RAM, CPU ve Manuel Optimizasyon
    ImGui::Begin("SistemOptimizer");
    {
        MEMORYSTATUSEX memInfo;
        memInfo.dwLength = sizeof(memInfo);
        if (GlobalMemoryStatusEx(&memInfo))
        {
            int ramUsage = memInfo.dwMemoryLoad;
            ULONGLONG usedMB = (memInfo.ullTotalPhys - memInfo.ullAvailPhys) / (1024 * 1024);
            ImGui::Text("RAM Kullanımı: %d%% (%llu MB)", ramUsage, usedMB);
            ImGui::ProgressBar(ramUsage / 100.0f, ImVec2(0.0f, 0.0f));
        }
        ImGui::Text("CPU Kullanımı: %.1f%%", g_CPUUsage);
        ImGui::ProgressBar(g_CPUUsage / 100.0f, ImVec2(0.0f, 0.0f));
    }
    if (ImGui::Button("Şimdi Optimizasyon Yap"))
    {
        OptimizeRAM();
        lastAutoOptTime = GetTickCount64();
    }
    ImGui::End();

    // Ayarlar Penceresi: FPS Limit, mod seçimi ve otomatik optimizasyon seçenekleri
    ImGui::Begin("Ayarlar");
    ImGui::Checkbox("Otomatik Optimizasyon", &settings.autoOptimizeEnabled);
    ImGui::InputInt("FPS Limit", &settings.userFPS);
    if (settings.userFPS < 1)
        settings.userFPS = 1;
    // Mod seçimi: Combo box ile
    const char* modeItems[] = { "Performans Modu", "Dengeli Mod", "Güç Tasarrufu Modu" };
    static int currentModeIndex = static_cast<int>(settings.mode);
    if (ImGui::Combo("Mod Seçimi", &currentModeIndex, modeItems, IM_ARRAYSIZE(modeItems)))
    {
        settings.mode = static_cast<OptimizerMode>(currentModeIndex);
    }

    ImGui::Checkbox("Windows Defender ve Windows Update'e Dokunma", &settings.protectSecurityServices);

    if (settings.autoOptimizeEnabled)
    {
        // Otomatik optimizasyon açıkken, dakika/yüzde seçenekleri gösterilsin
        ImGui::Checkbox("Dakika ile Optimizasyon", &settings.useFrequency);
        ImGui::Checkbox("Yüzde ile Optimizasyon", &settings.useThreshold);
        if (settings.useFrequency)
        {
            ImGui::InputInt("Optimizasyon Sıklığı (dakika)", &settings.optimizeFrequency);
        }
        if (settings.useThreshold)
        {
            ImGui::InputInt("Otomatik Temizleme Eşiği (%)", &settings.autoCleanThreshold);
        }
    }
    // Her durumda agresiflik slider ve "Ayarlari Uygula" butonu
    ImGui::SliderInt("Optimizasyon Agresifliği", &settings.optimizationAggressiveness, 0, 100);
    if (ImGui::Button("Ayarlari Uygula"))
    {
        // 1) Eğer yeni seçilen mod, eski mod ile aynıysa, tekrar çağırma
        static OptimizerMode lastMode = settings.mode;
        if (settings.mode == lastMode) {
            // Hiçbir şey yapma veya sadece "Ayarlar aynı, tekrar uygulamaya gerek yok." diyebilirsiniz
        }
        else {
            // Mod değiştiyse veya başka ayarlar değiştiyse
            ValidateAndSetDefaults();
            KillTimer(g_hWnd, TIMER_ID_RENDER);
            SetTimer(g_hWnd, TIMER_ID_RENDER, 1000 / settings.userFPS, NULL);
            ApplyHardwareSettingsForMode(); // Tek seferlik çağrı
            lastMode = settings.mode; // Eski modu güncelle
        }
    }
    ImGui::End();

    // Haric Tutulan Uygulamalar Penceresi
    ImGui::Begin("Haric Tutulan Uygulamalar");
    static char appPath[256] = "";
    ImGui::InputText("Uygulama Yolu", appPath, IM_ARRAYSIZE(appPath));
    if (ImGui::Button("Ekle"))
    {
        std::wstring wAppPath = StringToWString(std::string(appPath));
        AddExcludedApp(wAppPath);
        appPath[0] = '\0';
    }
    for (size_t i = 0; i < settings.excludedApps.size(); i++)
    {
        ImGui::Text("%ls", settings.excludedApps[i].c_str());
        ImGui::SameLine();
        std::string removeLabel = "Kaldır##" + std::to_string(i);
        if (ImGui::Button(removeLabel.c_str()))
        {
            RemoveExcludedApp(static_cast<int>(i));
        }
    }
    ImGui::End();

    // Sistem Özellikleri Penceresi (Türkçe, ASCII karakterlerle)
    ImGui::Begin("Sistem Özellikleri");
    ImGui::Text("%s", GetCPUInfo().c_str());
    ImGui::Text("%s", GetAllGPUInfo().c_str());
    ImGui::Text("%s", GetRAMInfo().c_str());
    ImGui::Text("%s", GetRAMSpeedInfo().c_str());
    ImGui::Text("%s", GetDiskDriveInfo().c_str());
    ImGui::Text("%s", GetMotherboardInfo().c_str());
    ImGui::End();

    // Otomatik Optimizasyon Kontrolü
    {
        ULONGLONG currentTime = GetTickCount64();
        bool shouldOptimize = false;
        if (settings.autoOptimizeEnabled)
        {
            if (settings.useFrequency)
            {
                ULONGLONG frequencyMs = static_cast<ULONGLONG>(settings.optimizeFrequency) * 60 * 1000;
                if ((currentTime - lastAutoOptTime) >= frequencyMs)
                    shouldOptimize = true;
            }
            if (settings.useThreshold)
            {
                MEMORYSTATUSEX memInfo;
                memInfo.dwLength = sizeof(memInfo);
                if (GlobalMemoryStatusEx(&memInfo))
                {
                    if (memInfo.dwMemoryLoad >= settings.autoCleanThreshold)
                        shouldOptimize = true;
                }
            }
            if (shouldOptimize)
            {
                OptimizeRAM();
                lastAutoOptTime = currentTime;
            }
        }
    }

    ImGui::Render();
    const float clear_color[4] = { 0.45f, 0.55f, 0.60f, 1.00f };
    g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
    g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_pSwapChain->Present(1, 0); // Vsync ile senkronize Present
}

// ---------------------
// WndProc Mesaj Fonksiyonu
// ---------------------
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg)
    {
    case WM_TIMER:
        if (wParam == TIMER_ID_RENDER)
        {
            RenderFrame();
        }
        break;
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
        {
            ShowWindow(hWnd, SW_HIDE);
            g_WindowHidden = true;
            Shell_NotifyIcon(NIM_ADD, &g_TrayIconData);
        }
        else if (g_pd3dDevice)
        {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, LOWORD(lParam), HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
            CreateRenderTarget();
        }
        return 0;
    case WM_CLOSE:
        // Pencereyi kapatmak yerine gizle
        ShowWindow(hWnd, SW_HIDE);
        g_WindowHidden = true;
        Shell_NotifyIcon(NIM_ADD, &g_TrayIconData);
        return 0;
    case WM_TRAYICON:
        if (lParam == WM_LBUTTONUP)
        {
            ShowWindow(hWnd, SW_RESTORE);
            SetForegroundWindow(hWnd);
            g_WindowHidden = false;
            Shell_NotifyIcon(NIM_DELETE, &g_TrayIconData);
        }
        break;
    case WM_DESTROY:
        KillTimer(hWnd, TIMER_ID_RENDER);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

// ---------------------
// _tWinMain - Uygulama Giriş Noktası
// ---------------------
int APIENTRY _tWinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPTSTR lpCmdLine, int nCmdShow)
{
    // Yönetici ayrıcalığı kontrolü
    if (!IsRunningAsAdmin())
    {
        if (!RelaunchAsAdmin())
        {
            MessageBox(nullptr, _T("Yönetici ayrıcalıkları gereklidir."), _T("Hata"), MB_ICONERROR);
            return 1;
        }
        return 0;
    }

    LoadSettings();

    if (!InitializeCPUUsage())
    {
        MessageBox(nullptr, _T("CPU kullanımı için PDH sorgusu başlatılamadı."), _T("Hata"), MB_ICONERROR);
        return 1;
    }

    HANDLE hCPUThread = CreateThread(NULL, 0, CPUUsageThread, NULL, 0, NULL);
    if (!hCPUThread)
    {
        MessageBox(nullptr, _T("CPU kullanımı güncelleme thread'i başlatılamadı."), _T("Hata"), MB_ICONERROR);
        return 1;
    }

    DetectGamesAndExclude();

    WNDCLASS wc = { 0 };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = _T("OptimizerWindowClass");
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClass(&wc);

    g_hWnd = CreateWindow(_T("OptimizerWindowClass"), _T("SistemOptimizer"), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 800, 600, NULL, NULL, hInstance, NULL);
    if (!g_hWnd)
        return 1;

    if (!CreateDeviceD3D(g_hWnd))
    {
        CleanupDeviceD3D();
        g_CPUThreadRunning = false;
        WaitForSingleObject(hCPUThread, INFINITE);
        CloseHandle(hCPUThread);
        return 1;
    }

    ShowWindow(g_hWnd, nCmdShow);
    UpdateWindow(g_hWnd);

    // ImGui Başlatma
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    ImGui::StyleColorsDark();
    ImGui_ImplWin32_Init(g_hWnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    // Ayarlardan FPS değeri okunuyor; eğer yoksa DEFAULT_FPS kullanılır.
    int timerInterval = 1000 / settings.userFPS;
    SetTimer(g_hWnd, TIMER_ID_RENDER, timerInterval, NULL);

    // Ana Mesaj Döngüsü: GetMessage() bloklanır.
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    // Temizlik
    g_CPUThreadRunning = false;
    WaitForSingleObject(hCPUThread, INFINITE);
    CloseHandle(hCPUThread);

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(g_hWnd);
    UnregisterClass(_T("OptimizerWindowClass"), hInstance);

    return (int)msg.wParam;
}
