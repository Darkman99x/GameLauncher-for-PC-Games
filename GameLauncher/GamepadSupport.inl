// ============================================================================
//  GamepadSupport.inl - поддержка геймпадов (XInput и DirectInput) в GameLauncher
//
//  Файл включается в GameLauncher.cpp перед разделом «Главное окно» и использует его
//  функции (Mk, S, FS, g_th, LvAdd, ForceForeground ...). Чистая логика (разбор файлов
//  RetroArch autoconfig, профили .cfg, привязки) лежит в GamepadCore.h.
//
//  Как это устроено:
//   1. Отдельный поток раз в ~8 мс опрашивает все геймпады (XInput - через xinput1_4.dll,
//      остальные - через DirectInput 8 в фоновом режиме, поэтому нажатия видны и в игре).
//   2. У каждого геймпада есть профиль: раскладка (логическая кнопка -> физический вход,
//      берётся из RetroArch\autoconfig\dinput|xinput или встроенная) и привязки действий
//      лаунчера. Профили хранятся в launcher_data\gamepad\*.cfg.
//   3. Поток превращает нажатия в действия (вверх, выбрать, назад ...) и шлёт их главному
//      окну сообщением WM_PAD_EVENT. Окно по активному окну лаунчера решает, что делать.
//   4. Если активно окно игры - работают только «долгие» действия (Start 2 с = редактор шейдеров).
// ============================================================================

#define WM_PAD_EVENT   (WM_APP + 20)    // LOWORD(w) = PA_*, HIWORD(w) = PADF_*, l = номер устройства
#define WM_PAD_DEVICES (WM_APP + 21)    // список геймпадов изменился; w = 1: подключён неизвестный геймпад (l = его номер)
#define WM_PAD_LEARNED (WM_APP + 22)    // при переназначении нажат вход: w = PadRawEncode, l = номер устройства
enum { PADF_REPEAT = 1, PADF_CHORD = 2 };
static const UINT_PTR kTimerPad = 8;    // таймер главного окна: отложенный вопрос про неизвестный геймпад

struct PadInfo {
    int id = 0, kind = PAD_DRV_DINPUT;
    std::wstring name, key;
    int vid = 0, pid = 0;
};

static std::mutex g_padMx;                                    // защищает всё, что ниже до g_padThread
static std::vector<PadInfo> g_padInfos;                       // подключённые геймпады
static std::map<std::wstring, PadProfile> g_padProf;          // действующий профиль по ключу устройства
static std::map<std::wstring, std::wstring> g_padAssoc;       // ключ устройства -> имя выбранного пресета ("" = авто)
static std::wstring g_padAutoUser, g_padAutoUsed;             // папка autoconfig, выбранная вручную / найденная

static std::atomic<int> g_padProfGen(0), g_padLastId(0), g_padHoldMs(2000);
static std::atomic<int> g_padIdxCntD(0), g_padIdxCntX(0);
static std::atomic<unsigned> g_padLiveMask(0);               // нажатые сейчас кнопки: биты PadLg, с 16-го - левый стик
static std::atomic<bool> g_padEnabled(true), g_padStop(false), g_padRescan(false), g_padLearnOn(false);
static std::atomic<int> g_padLearnDev(0);
static std::wstring g_padDir, g_padCfgFile;
static std::thread g_padThread;
static int g_padPendingUnknown = 0;

// ----------------------------------------------------------------------------
//  Настройки и пресеты в файлах .cfg
// ----------------------------------------------------------------------------
static void PadSaveSettings() {
    std::wstring o = L"# Game Launcher: настройки геймпадов (какой пресет выбран для какого устройства)\r\n";
    auto put = [&](const std::wstring& k, const std::wstring& v) { o += k + L" = \"" + PadCleanVal(v) + L"\"\r\n"; };
    put(L"enabled", g_padEnabled.load() ? L"1" : L"0");
    put(L"hold_ms", std::to_wstring(g_padHoldMs.load()));
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        put(L"autoconfig_dir", g_padAutoUser);
        for (const auto& kv : g_padAssoc) put(L"dev_" + kv.first, kv.second);
    }
    WriteFileAtomic(g_padCfgFile, o);
}

static void PadLoadSettings() {
    PadKV kv;
    PadParseKV(Utf8ToW(ReadAllBytes(g_padCfgFile)), kv);
    std::lock_guard<std::mutex> lk(g_padMx);
    for (const auto& e : kv) {
        if (e.first == L"enabled") g_padEnabled = (e.second != L"0");
        else if (e.first == L"hold_ms") { int v = PadToInt(e.second); if (v >= 500 && v <= 10000) g_padHoldMs = v; }
        else if (e.first == L"autoconfig_dir") g_padAutoUser = e.second;
        else if (e.first.compare(0, 4, L"dev_") == 0) g_padAssoc[e.first.substr(4)] = e.second;
    }
}

static std::wstring PadPresetPath(const std::wstring& name) { return g_padDir + L"\\" + PadSafeFileName(name) + L".cfg"; }

static bool PadLoadPreset(const std::wstring& name, PadProfile& p) {
    std::wstring path = PadPresetPath(name);
    if (!FileExists(path)) return false;
    if (!PadProfileFromText(Utf8ToW(ReadAllBytes(path)), p)) return false;
    p.name = name;
    return true;
}

static void PadSavePreset(const PadProfile& p) { WriteFileAtomic(PadPresetPath(p.name), PadProfileToText(p)); }

static std::vector<std::wstring> PadListPresets() {
    std::vector<std::wstring> v;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_padDir + L"\\*.cfg").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return v;
    do {
        std::wstring n = fd.cFileName;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || n.size() < 5 || n[0] == L'_' || FileExt(n) != L".cfg") continue;
        v.push_back(n.substr(0, n.size() - 4));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(v.begin(), v.end(), [](const std::wstring& a, const std::wstring& b) { return lstrcmpiW(a.c_str(), b.c_str()) < 0; });
    return v;
}

// ----------------------------------------------------------------------------
//  Индекс файлов RetroArch autoconfig (RetroArch\autoconfig\dinput и \xinput)
// ----------------------------------------------------------------------------
struct PadCfgEntry { std::wstring path, dev; int vid = 0, pid = 0; };
static std::vector<PadCfgEntry> g_padIdxD, g_padIdxX;         // под g_padMx

static bool PadDirExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool PadIsAutoconfigRoot(const std::wstring& d) {
    return !d.empty() && (PadDirExists(d + L"\\dinput") || PadDirExists(d + L"\\xinput"));
}

// Где искать папку autoconfig: выбранная вручную, рядом с лаунчером, в launcher_data,
// а также рядом с папкой шейдеров (RetroArch\shaders\shaders_slang -> RetroArch\autoconfig).
static std::wstring PadFindAutoconfigRoot(const std::wstring& user) {
    std::vector<std::wstring> c;
    std::wstring exeDir = FileDir(g_dataDir);
    if (!user.empty()) {
        c.push_back(user);
        c.push_back(user + L"\\autoconfig");
        c.push_back(user + L"\\RetroArch\\autoconfig");
    }
    c.push_back(exeDir + L"\\RetroArch\\autoconfig");
    c.push_back(exeDir + L"\\autoconfig");
    c.push_back(g_dataDir + L"\\RetroArch\\autoconfig");
    c.push_back(g_dataDir + L"\\autoconfig");
    c.push_back(FileDir(exeDir) + L"\\RetroArch\\autoconfig");
    std::wstring d = g_shaderDir;
    for (int i = 0; i < 5 && !d.empty(); ++i) { c.push_back(d + L"\\autoconfig"); d = FileDir(d); }
    for (const auto& x : c) if (PadIsAutoconfigRoot(x)) return x;
    return L"";
}

static void PadScanDir(const std::wstring& dir, std::vector<PadCfgEntry>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.cfg").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || FileExt(n) != L".cfg" || fd.nFileSizeLow > 65536) continue;
        PadCfgEntry e;
        e.path = dir + L"\\" + n;
        PadCfgInfo info;
        PadParseRetro(Utf8ToW(ReadAllBytes(e.path)), info, nullptr);
        e.dev = info.dev;
        e.vid = info.vid;
        e.pid = info.pid;
        out.push_back(e);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void PadRescanAutoconfig() {                            // вызывается из потока опроса
    std::wstring root;
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        root = g_padAutoUsed;
    }
    std::vector<PadCfgEntry> d, x;
    if (!root.empty()) {
        PadScanDir(root + L"\\dinput", d);
        PadScanDir(root + L"\\xinput", x);
    }
    int nd = (int)d.size(), nx = (int)x.size();
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        g_padIdxD.swap(d);
        g_padIdxX.swap(x);
    }
    g_padIdxCntD = nd;
    g_padIdxCntX = nx;
    Log(L"Геймпады: autoconfig RetroArch: %ls (dinput: %d, xinput: %d файлов)", root.empty() ? L"не найден" : root.c_str(), nd, nx);
}

// из окна: выбрать/пересчитать папку autoconfig (сканирует поток опроса)
static void PadRefreshAutoRoot() {
    std::wstring user;
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        user = g_padAutoUser;
    }
    std::wstring root = PadFindAutoconfigRoot(user);
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        g_padAutoUsed = root;
    }
    g_padRescan = true;
}

static const PadCfgEntry* PadMatchCfg(const std::vector<PadCfgEntry>& v, int vid, int pid, const std::wstring& name) {
    std::wstring ln = PadLowerW(name);
    const PadCfgEntry* byIds = nullptr;
    if (vid || pid) {
        for (const auto& e : v) {
            if (e.vid != vid || e.pid != pid) continue;
            if (PadLowerW(e.dev) == ln) return &e;             // совпали и номера, и имя
            if (!byIds) byIds = &e;
        }
        if (byIds) return byIds;
    }
    for (const auto& e : v)
        if (!e.dev.empty() && PadLowerW(e.dev) == ln) return &e;
    return nullptr;
}

static const PadCfgEntry* PadMatchXInputCfg(const std::vector<PadCfgEntry>& v) {
    for (const auto& e : v) if (PadLowerW(e.dev).find(L"xinput") != std::wstring::npos) return &e;
    return v.empty() ? nullptr : &v[0];
}

// ----------------------------------------------------------------------------
//  Имена, ключи и профили устройств
// ----------------------------------------------------------------------------
static std::wstring PadHex4(int v, bool upper) {
    wchar_t b[16];
    swprintf_s(b, upper ? L"%04X" : L"%04x", v & 0xFFFF);
    return b;
}

static std::wstring PadDevKey(bool xi, int vid, int pid) {
    return xi ? std::wstring(L"xinput") : L"dinput_" + PadHex4(vid, false) + L"_" + PadHex4(pid, false);
}

static std::wstring PadAutoPresetName(bool xi, int vid, int pid, const std::wstring& name) {
    if (xi) return L"Xbox 360 / XInput";
    return PadSafeFileName(name) + L" [" + PadHex4(vid, true) + L"-" + PadHex4(pid, true) + L"]";
}

// профиль «по умолчанию»: раскладка из RetroArch autoconfig, иначе встроенная
static PadProfile PadBuildAuto(bool xi, int vid, int pid, const std::wstring& name) {
    PadProfile p;
    p.driver = xi ? PAD_DRV_XINPUT : PAD_DRV_DINPUT;
    p.devName = name;
    p.vid = vid;
    p.pid = pid;
    p.family = PadFamilyOf(xi, vid, pid, name);
    p.name = PadAutoPresetName(xi, vid, pid, name);

    std::wstring path;
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        const PadCfgEntry* e = xi ? PadMatchXInputCfg(g_padIdxX) : PadMatchCfg(g_padIdxD, vid, pid, name);
        if (e) path = e->path;
    }
    bool ok = false;
    if (!path.empty()) {
        PadCfgInfo info;
        PadLayout L;
        PadParseRetro(Utf8ToW(ReadAllBytes(path)), info, &L);
        if (xi) ok = PadValidateXInputLayout(L);
        else ok = L.lg[LG_A].valid() && (L.lg[LG_UP].valid() || L.stick[PAD_STK_U].valid());
        if (ok) {
            p.layout = L;
            p.source = L"RetroArch: " + FileName(path);
            p.known = true;
        }
    }
    if (!ok) {
        if (xi) {
            p.layout = PadLayoutXInput();
            p.source = TR(L"встроенная раскладка Xbox 360 / XInput");
            p.known = true;
        } else if (vid == 0x054C) {
            p.layout = PadLayoutDS4();
            p.source = TR(L"встроенная раскладка DualShock / DualSense (DirectInput)");
            p.known = true;
        } else {
            p.layout = PadLayoutDInputGeneric();
            p.source = TR(L"конфиг не найден: временная раскладка, назначьте кнопки");
            p.known = false;
        }
    }
    bool anyStick = false;
    for (int s = 0; s < PAD_STK_COUNT; ++s) if (p.layout.stick[s].valid()) anyStick = true;
    if (!anyStick) PadSetStick01(p.layout);                    // левый стик как запасная навигация
    PadDefaultBindings(p);
    return p;
}

// ----------------------------------------------------------------------------
//  Устройства: XInput и DirectInput
// ----------------------------------------------------------------------------
typedef DWORD(WINAPI* PadXiGetFn)(DWORD, XINPUT_STATE*);
static PadXiGetFn g_padXiGet = nullptr;

static void PadLoadXInput() {
    const wchar_t* dlls[] = { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" };
    for (const wchar_t* d : dlls) {
        HMODULE m = LoadLibraryW(d);
        if (!m) continue;
        g_padXiGet = (PadXiGetFn)GetProcAddress(m, "XInputGetState");
        if (g_padXiGet) return;
    }
}

struct PadDevice {
    int id = 0, kind = PAD_DRV_DINPUT, xi = 0, fails = 0;
    IDirectInputDevice8W* di = nullptr;
    GUID guid = {};
    std::wstring name, key;
    int vid = 0, pid = 0;
    bool restInit = false, learning = false, quiet = false, modUsed = false, wasAny = false;
    PadRawState st, learnBase;
    PadProfile prof;
    bool down[PA_COUNT] = {};
    bool holdFired[PA_COUNT] = {};
    DWORD downSince[PA_COUNT] = {}, nextRep[PA_COUNT] = {};
    ~PadDevice() {
        if (di) { di->Unacquire(); di->Release(); di = nullptr; }
    }
};

static PadProfile PadResolve(const PadDevice& d) {
    std::wstring assoc;
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        auto it = g_padAssoc.find(d.key);
        if (it != g_padAssoc.end()) assoc = it->second;
    }
    if (!assoc.empty()) {
        PadProfile p;
        if (PadLoadPreset(assoc, p)) return p;
    }
    return PadBuildAuto(d.kind == PAD_DRV_XINPUT, d.vid, d.pid, d.name);
}

// устройства DirectInput, которые на самом деле являются XInput (их нельзя опрашивать дважды)
static std::set<DWORD> PadXInputVidPids() {
    std::set<DWORD> s;
    UINT n = 0;
    if (GetRawInputDeviceList(nullptr, &n, sizeof(RAWINPUTDEVICELIST)) != 0 || n == 0) return s;
    std::vector<RAWINPUTDEVICELIST> l(n);
    n = GetRawInputDeviceList(l.data(), &n, sizeof(RAWINPUTDEVICELIST));
    if (n == (UINT)-1) return s;
    for (UINT i = 0; i < n; ++i) {
        if (l[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info = {};
        info.cbSize = sizeof(info);
        UINT sz = sizeof(info);
        if (GetRawInputDeviceInfoW(l[i].hDevice, RIDI_DEVICEINFO, &info, &sz) == (UINT)-1) continue;
        UINT nameLen = 0;
        GetRawInputDeviceInfoW(l[i].hDevice, RIDI_DEVICENAME, nullptr, &nameLen);
        if (nameLen == 0) continue;
        std::wstring name(nameLen, L'\0');
        if (GetRawInputDeviceInfoW(l[i].hDevice, RIDI_DEVICENAME, &name[0], &nameLen) == (UINT)-1) continue;
        if (name.find(L"IG_") != std::wstring::npos)
            s.insert(MAKELONG((WORD)info.hid.dwVendorId, (WORD)info.hid.dwProductId));
    }
    return s;
}

static BOOL CALLBACK PadEnumDI(const DIDEVICEINSTANCEW* inst, VOID* ctx) {
    ((std::vector<DIDEVICEINSTANCEW>*)ctx)->push_back(*inst);
    return DIENUM_CONTINUE;
}

static bool PadOpenDI(IDirectInput8W* di, PadDevice& d) {
    if (FAILED(di->CreateDevice(d.guid, &d.di, nullptr)) || !d.di) { d.di = nullptr; return false; }
    d.di->SetDataFormat(&c_dfDIJoystick2);
    d.di->SetCooperativeLevel(g_hwnd, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
    DIPROPRANGE pr = {};
    pr.diph.dwSize = sizeof(pr);
    pr.diph.dwHeaderSize = sizeof(pr.diph);
    pr.diph.dwHow = DIPH_DEVICE;
    pr.lMin = -32767;
    pr.lMax = 32767;
    d.di->SetProperty(DIPROP_RANGE, &pr.diph);
    DIPROPDWORD dz = {};
    dz.diph.dwSize = sizeof(dz);
    dz.diph.dwHeaderSize = sizeof(dz.diph);
    dz.diph.dwHow = DIPH_DEVICE;
    dz.dwData = 0;
    d.di->SetProperty(DIPROP_DEADZONE, &dz.diph);
    d.di->Acquire();
    return true;
}

static void PadFillDi(PadRawState& s, const DIJOYSTATE2& js) {
    for (int i = 0; i < 128; ++i) s.btn[i] = (js.rgbButtons[i] & 0x80) != 0;
    for (int h = 0; h < 4; ++h) {
        DWORD pov = js.rgdwPOV[h];
        bool c = (LOWORD(pov) == 0xFFFF);
        int a = c ? -1 : (int)pov;
        s.hat[h][0] = !c && (a >= 31500 || a <= 4500);
        s.hat[h][1] = !c && a >= 4500 && a <= 13500;
        s.hat[h][2] = !c && a >= 13500 && a <= 22500;
        s.hat[h][3] = !c && a >= 22500 && a <= 31500;
    }
    s.axis[0] = js.lX;  s.axis[1] = js.lY;  s.axis[2] = js.lZ;
    s.axis[3] = js.lRx; s.axis[4] = js.lRy; s.axis[5] = js.lRz;
    s.axis[6] = js.rglSlider[0]; s.axis[7] = js.rglSlider[1];
}

// false = устройство отключено
static bool PadPoll(PadDevice& d) {
    PadRawState& s = d.st;
    if (d.kind == PAD_DRV_XINPUT) {
        XINPUT_STATE xs = {};
        if (!g_padXiGet || g_padXiGet((DWORD)d.xi, &xs) != ERROR_SUCCESS) return false;
        const XINPUT_GAMEPAD& g = xs.Gamepad;
        WORD b = g.wButtons;
        memset(s.btn, 0, sizeof(s.btn));
        memset(s.hat, 0, sizeof(s.hat));
        s.btn[0] = (b & XINPUT_GAMEPAD_A) != 0;
        s.btn[1] = (b & XINPUT_GAMEPAD_B) != 0;
        s.btn[2] = (b & XINPUT_GAMEPAD_X) != 0;
        s.btn[3] = (b & XINPUT_GAMEPAD_Y) != 0;
        s.btn[4] = (b & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
        s.btn[5] = (b & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0;
        s.btn[6] = (b & XINPUT_GAMEPAD_START) != 0;
        s.btn[7] = (b & XINPUT_GAMEPAD_BACK) != 0;
        s.btn[8] = (b & XINPUT_GAMEPAD_LEFT_THUMB) != 0;
        s.btn[9] = (b & XINPUT_GAMEPAD_RIGHT_THUMB) != 0;
        s.hat[0][0] = (b & XINPUT_GAMEPAD_DPAD_UP) != 0;
        s.hat[0][1] = (b & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
        s.hat[0][2] = (b & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
        s.hat[0][3] = (b & XINPUT_GAMEPAD_DPAD_LEFT) != 0;
        s.axis[0] = g.sThumbLX;
        s.axis[1] = -(int)g.sThumbLY;                          // как в RetroArch: вверх = минус
        s.axis[2] = g.sThumbRX;
        s.axis[3] = -(int)g.sThumbRY;
        s.axis[4] = (int)g.bLeftTrigger * 32767 / 255;
        s.axis[5] = (int)g.bRightTrigger * 32767 / 255;
        s.axis[6] = s.axis[7] = 0;
        if (!d.restInit) { memset(s.rest, 0, sizeof(s.rest)); d.restInit = true; }
        return true;
    }
    if (!d.di) return false;
    DIJOYSTATE2 js = {};
    d.di->Poll();
    HRESULT hr = d.di->GetDeviceState(sizeof(js), &js);
    if (FAILED(hr)) {
        d.di->Acquire();
        hr = d.di->GetDeviceState(sizeof(js), &js);
        if (FAILED(hr)) return ++d.fails < 60;                 // устройство пропало - уберём через ~0,5 с
    }
    d.fails = 0;
    PadFillDi(s, js);
    if (!d.restInit) {
        for (int a = 0; a < 8; ++a) s.rest[a] = s.axis[a];
        d.restInit = true;
    }
    return true;
}

static bool PadAnyDown(const PadRawState& s) {
    for (int i = 0; i < 128; ++i) if (s.btn[i]) return true;
    for (int h = 0; h < 4; ++h) for (int d = 0; d < 4; ++d) if (s.hat[h][d]) return true;
    for (int a = 0; a < 8; ++a) {
        PadRaw p; p.type = PR_AXP; p.idx = (uint8_t)a;
        PadRaw n; n.type = PR_AXN; n.idx = (uint8_t)a;
        if (PadRawDown(s, p) || PadRawDown(s, n)) return true;
    }
    return false;
}

// ----------------------------------------------------------------------------
//  Из нажатий - в действия лаунчера
// ----------------------------------------------------------------------------
static void PadPost(int act, int flags, int devId) {
    if (g_hwnd) PostMessageW(g_hwnd, WM_PAD_EVENT, MAKEWPARAM(act, flags), (LPARAM)devId);
}

static void PadProcess(PadDevice& d, bool learnActive) {
    DWORD now = GetTickCount();
    bool cur[PA_COUNT];
    for (int a = 0; a < PA_COUNT; ++a) {
        cur[a] = false;
        for (const auto& r : d.prof.bind[a]) if (PadRawDown(d.st, r)) { cur[a] = true; break; }
    }
    bool anyNow = PadAnyDown(d.st);
    if (anyNow && !d.wasAny) g_padLastId = d.id;               // этим геймпадом пользуются сейчас
    d.wasAny = anyNow;

    if (d.id == g_padLastId.load()) {                          // состояние кнопок для рисунка в окне настроек
        unsigned m = 0;
        for (int g = 0; g < LG_COUNT; ++g) if (d.prof.layout.lg[g].valid() && PadRawDown(d.st, d.prof.layout.lg[g])) m |= 1u << g;
        for (int s = 0; s < PAD_STK_COUNT; ++s) if (d.prof.layout.stick[s].valid() && PadRawDown(d.st, d.prof.layout.stick[s])) m |= 1u << (16 + s);
        g_padLiveMask = m;
    }

    if (learnActive || d.quiet) {                              // идёт переназначение или ждём, пока отпустят кнопки
        if (d.quiet && !anyNow) d.quiet = false;
        for (int a = 0; a < PA_COUNT; ++a) { d.down[a] = cur[a]; d.holdFired[a] = cur[a]; }
        return;
    }

    bool confirmTap = false;                                   // «Выбрать» и «Зажать» на одной кнопке: выбор срабатывает при отпускании
    for (const auto& r : d.prof.bind[PA_CONFIRM])
        for (const auto& q : d.prof.bind[PA_MOD]) if (r == q) confirmTap = true;
    bool mod = cur[PA_MOD];
    if (cur[PA_MOD] && !d.down[PA_MOD]) d.modUsed = false;
    int holdMs = g_padHoldMs.load();

    for (int a = 0; a < PA_COUNT; ++a) {
        bool was = d.down[a], is = cur[a];
        if (is && !was) { d.downSince[a] = now; d.holdFired[a] = false; d.nextRep[a] = now + 420; }
        if (a <= PA_RIGHT) {                                   // направления: нажатие и автоповтор
            if (is && (!was || now >= d.nextRep[a])) {
                int fl = was ? PADF_REPEAT : 0;
                if (mod) { fl |= PADF_CHORD; d.modUsed = true; }
                PadPost(a, fl, d.id);
                if (was) d.nextRep[a] = now + 80;
            }
        } else if (a == PA_PGUP || a == PA_PGDN) {
            if (is && (!was || now >= d.nextRep[a])) {
                PadPost(a, was ? PADF_REPEAT : 0, d.id);
                if (was) d.nextRep[a] = now + 100;
            }
        } else if (a == PA_CONFIRM) {
            if (confirmTap) { if (was && !is && !d.modUsed) PadPost(a, 0, d.id); }
            else if (is && !was) PadPost(a, 0, d.id);
        } else if (a == PA_MOD) {
            // сам модификатор действий не вызывает
        } else if (kPadActs[a].hold) {                         // долгое нажатие
            if (is && !d.holdFired[a] && now - d.downSince[a] >= (DWORD)holdMs) {
                d.holdFired[a] = true;
                PadPost(a, 0, d.id);
            }
        } else if (is && !was) {
            PadPost(a, 0, d.id);
        }
        d.down[a] = is;
    }
}

// переназначение: ждём первый новый вход
static void PadLearnTick(PadDevice& d) {
    int target = g_padLearnDev.load();
    bool mine = (target == 0 || target == d.id);
    if (!g_padLearnOn.load() || !mine) { d.learning = false; return; }
    if (!d.learning) { d.learning = true; d.learnBase = d.st; return; }   // всё, что нажато сейчас, не считается
    for (int i = 0; i < 128; ++i) d.learnBase.btn[i] = d.learnBase.btn[i] && d.st.btn[i];
    for (int h = 0; h < 4; ++h) for (int k = 0; k < 4; ++k) d.learnBase.hat[h][k] = d.learnBase.hat[h][k] && d.st.hat[h][k];
    for (int a = 0; a < 8; ++a)
        if (abs(d.st.axis[a]) < kPadAxisThr) d.learnBase.axis[a] = d.st.axis[a];   // отпущенное можно нажать снова
    PadRaw r;
    if (PadScanNewPress(d.st, d.learnBase, r)) {
        d.learning = false;
        d.quiet = true;
        g_padLearnOn = false;
        PostMessageW(g_hwnd, WM_PAD_LEARNED, (WPARAM)PadRawEncode(r), (LPARAM)d.id);
    }
}

// ----------------------------------------------------------------------------
//  Поток опроса
// ----------------------------------------------------------------------------
typedef std::vector<std::unique_ptr<PadDevice>> PadDevList;

static void PadPublish(const PadDevList& devs, int unknownId) {
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        g_padInfos.clear();
        for (const auto& d : devs) {
            PadInfo i;
            i.id = d->id; i.kind = d->kind; i.name = d->name; i.key = d->key; i.vid = d->vid; i.pid = d->pid;
            g_padInfos.push_back(i);
        }
    }
    bool ok = false;
    for (const auto& d : devs) if (d->id == g_padLastId.load()) ok = true;
    if (!ok) g_padLastId = devs.empty() ? 0 : devs[0]->id;
    if (devs.empty()) g_padLiveMask = 0;
    if (g_hwnd) PostMessageW(g_hwnd, WM_PAD_DEVICES, unknownId ? 1 : 0, (LPARAM)unknownId);
}

static void PadAddDevice(PadDevList& devs, std::unique_ptr<PadDevice> d, int& nextId, std::set<std::wstring>& prompted,
                         int& unknownId) {
    d->id = nextId++;
    d->prof = PadResolve(*d);
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        auto it = g_padProf.find(d->key);
        if (it == g_padProf.end()) g_padProf[d->key] = d->prof;
        else d->prof = it->second;
    }
    Log(L"Геймпад подключён: «%ls» (%ls, %04X:%04X), раскладка: %ls", d->name.c_str(),
        d->kind == PAD_DRV_XINPUT ? L"XInput" : L"DirectInput", d->vid & 0xFFFF, d->pid & 0xFFFF, d->prof.source.c_str());
    if (!d->prof.known && prompted.insert(d->key).second) unknownId = d->id;
    devs.push_back(std::move(d));
}

static bool PadEnumerate(IDirectInput8W* di, PadDevList& devs, int& nextId, std::set<std::wstring>& prompted, int& unknownId) {
    bool changed = false;
    // --- XInput ---
    if (g_padXiGet) {
        for (int i = 0; i < 4; ++i) {
            XINPUT_STATE xs = {};
            bool conn = g_padXiGet((DWORD)i, &xs) == ERROR_SUCCESS;
            bool have = false;
            for (const auto& d : devs) if (d->kind == PAD_DRV_XINPUT && d->xi == i) have = true;
            if (conn && !have) {
                std::unique_ptr<PadDevice> d(new PadDevice());
                d->kind = PAD_DRV_XINPUT;
                d->xi = i;
                d->name = L"XInput-геймпад (игрок " + std::to_wstring(i + 1) + L")";
                d->key = PadDevKey(true, 0, 0);
                PadAddDevice(devs, std::move(d), nextId, prompted, unknownId);
                changed = true;
            }
        }
    }
    // --- DirectInput ---
    if (di) {
        std::set<DWORD> xiIds;
        if (g_padXiGet) xiIds = PadXInputVidPids();
        std::vector<DIDEVICEINSTANCEW> list;
        di->EnumDevices(DI8DEVCLASS_GAMECTRL, PadEnumDI, &list, DIEDFL_ATTACHEDONLY);
        std::vector<DIDEVICEINSTANCEW> real;
        for (const auto& inst : list) {
            BYTE type = (BYTE)(inst.dwDevType & 0xFF);
            if (type == DI8DEVTYPE_DRIVING || type == DI8DEVTYPE_FLIGHT) continue;      // руль и штурвал - не геймпады
            if (xiIds.count(inst.guidProduct.Data1)) continue;                          // это XInput-устройство
            real.push_back(inst);
        }
        for (size_t k = 0; k < devs.size();) {                                          // убрать пропавшие
            if (devs[k]->kind != PAD_DRV_DINPUT) { ++k; continue; }
            bool still = false;
            for (const auto& inst : real) if (IsEqualGUID(inst.guidInstance, devs[k]->guid)) still = true;
            if (!still) {
                Log(L"Геймпад отключён: «%ls»", devs[k]->name.c_str());
                devs.erase(devs.begin() + k);
                changed = true;
            } else {
                ++k;
            }
        }
        for (const auto& inst : real) {                                                 // добавить новые
            bool have = false;
            for (const auto& d : devs) if (d->kind == PAD_DRV_DINPUT && IsEqualGUID(d->guid, inst.guidInstance)) have = true;
            if (have) continue;
            std::unique_ptr<PadDevice> d(new PadDevice());
            d->kind = PAD_DRV_DINPUT;
            d->guid = inst.guidInstance;
            d->name = inst.tszProductName;
            d->vid = (int)LOWORD(inst.guidProduct.Data1);
            d->pid = (int)HIWORD(inst.guidProduct.Data1);
            d->key = PadDevKey(false, d->vid, d->pid);
            if (!PadOpenDI(di, *d)) continue;
            PadAddDevice(devs, std::move(d), nextId, prompted, unknownId);
            changed = true;
        }
    }
    return changed;
}

static void PadThreadProc() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    PadLoadXInput();
    IDirectInput8W* di = nullptr;
    if (FAILED(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, (void**)&di, nullptr)))
        di = nullptr;
    Log(L"Геймпады: XInput %ls, DirectInput %ls", g_padXiGet ? L"доступен" : L"недоступен", di ? L"доступен" : L"недоступен");

    PadDevList devs;
    std::set<std::wstring> prompted;
    int nextId = 1, lastGen = -1;
    DWORD lastEnum = 0;
    bool needEnum = true;
    g_padRescan = true;

    while (!g_padStop.load()) {
        DWORD now = GetTickCount();
        bool changed = false;
        int unknownId = 0;

        if (g_padRescan.exchange(false)) {                     // новая папка autoconfig: раскладки пересчитываются
            PadRescanAutoconfig();
            for (auto& d : devs) {
                PadProfile p = PadResolve(*d);
                {
                    std::lock_guard<std::mutex> lk(g_padMx);
                    g_padProf[d->key] = p;
                }
                d->prof = p;
                if (!p.known && prompted.insert(d->key).second) unknownId = d->id;
            }
            ++g_padProfGen;
            lastGen = g_padProfGen.load();
            changed = true;
        }
        if (!g_padEnabled.load()) {
            g_padLiveMask = 0;
            if (changed) PadPublish(devs, unknownId);
            Sleep(150);
            continue;
        }
        if (needEnum || now - lastEnum > 1500) {
            if (PadEnumerate(di, devs, nextId, prompted, unknownId)) changed = true;
            lastEnum = now;
            needEnum = false;
        }
        int gen = g_padProfGen.load();
        if (gen != lastGen) {                                  // профиль изменили в окне настроек
            lastGen = gen;
            std::lock_guard<std::mutex> lk(g_padMx);
            for (auto& d : devs) {
                auto it = g_padProf.find(d->key);
                if (it != g_padProf.end()) d->prof = it->second;
            }
        }
        for (size_t i = 0; i < devs.size();) {
            PadDevice& d = *devs[i];
            if (!PadPoll(d)) {
                Log(L"Геймпад отключён: «%ls»", d.name.c_str());
                devs.erase(devs.begin() + i);
                changed = true;
                continue;
            }
            PadLearnTick(d);
            PadProcess(d, g_padLearnOn.load());
            ++i;
        }
        if (changed) PadPublish(devs, unknownId);
        Sleep(8);
    }
    devs.clear();
    if (di) di->Release();
    CoUninitialize();
}

// ----------------------------------------------------------------------------
//  Доступ из окон (поток интерфейса)
// ----------------------------------------------------------------------------
static std::vector<PadInfo> PadGetInfos() {
    std::lock_guard<std::mutex> lk(g_padMx);
    return g_padInfos;
}

static bool PadGetInfoById(int id, PadInfo& out) {
    std::lock_guard<std::mutex> lk(g_padMx);
    for (const auto& i : g_padInfos) if (i.id == id) { out = i; return true; }
    return false;
}

static bool PadGetProfile(const std::wstring& key, PadProfile& out) {
    std::lock_guard<std::mutex> lk(g_padMx);
    auto it = g_padProf.find(key);
    if (it == g_padProf.end()) return false;
    out = it->second;
    return true;
}

// сделать профиль действующим для устройства и запомнить выбор
static void PadSetActive(const std::wstring& key, const PadProfile& p, const std::wstring& assocName) {
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        g_padProf[key] = p;
        g_padAssoc[key] = assocName;
    }
    ++g_padProfGen;
    PadSaveSettings();
}

// сохранить профиль в пресет (файл .cfg) и сделать действующим
static void PadCommitProfile(const std::wstring& key, PadProfile p) {
    if (p.name.empty()) p.name = PadAutoPresetName(p.driver == PAD_DRV_XINPUT, p.vid, p.pid, p.devName);
    PadSavePreset(p);
    PadSetActive(key, p, p.name);
}

static void PadResetToAuto(const PadInfo& di) {
    PadProfile p = PadBuildAuto(di.kind == PAD_DRV_XINPUT, di.vid, di.pid, di.name);
    PadSetActive(di.key, p, L"");
}

static void PadInit() {
    g_padDir = g_dataDir + L"\\gamepad";
    SHCreateDirectoryExW(nullptr, g_padDir.c_str(), nullptr);
    g_padCfgFile = g_padDir + L"\\_gamepad.cfg";
    PadLoadSettings();
    PadRefreshAutoRoot();
    g_padStop = false;
    g_padThread = std::thread(PadThreadProc);
    SetTimer(g_hwnd, kTimerPad, 1500, nullptr);
    Log(L"Геймпады: поддержка запущена (%ls)", g_padEnabled.load() ? L"включена" : L"выключена");
}

static void PadShutdown() {
    g_padStop = true;
    g_padLearnOn = false;
    if (g_padThread.joinable()) g_padThread.join();
    if (g_hwnd) KillTimer(g_hwnd, kTimerPad);
}

// ----------------------------------------------------------------------------
//  Управление окнами лаунчера с геймпада
//
//  Действие приходит из потока опроса сообщением WM_PAD_EVENT. Дальше смотрим, какое окно
//  активно: если окно чужое (игра) - работают только долгие действия (редактор шейдеров,
//  скриншот, шейдер вкл/выкл); если наше - двигаем фокус / нажимаем кнопки в этом окне.
// ----------------------------------------------------------------------------
enum { PCTX_MAIN = 0, PCTX_DIALOG, PCTX_EDITOR, PCTX_PAGE, PCTX_VIEWER, PCTX_OTHER };

static bool PadIsOurs(HWND h) {
    DWORD pid = 0;
    if (h) GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

static std::wstring PadCls(HWND h) {
    wchar_t c[80] = {};
    GetClassNameW(h, c, 79);
    return c;
}

static void PadSendVk(WORD vk, bool shift = false) {        // нажатие клавиши в активном окне (системные диалоги, меню)
    INPUT in[6] = {};
    int n = 0;
    auto key = [&](WORD v, bool up) {
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = v;
        in[n].ki.wScan = (WORD)MapVirtualKeyW(v, MAPVK_VK_TO_VSC);
        in[n].ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | ((v >= VK_PRIOR && v <= VK_DOWN) ? KEYEVENTF_EXTENDEDKEY : 0);
        ++n;
    };
    if (shift) key(VK_SHIFT, false);
    key(vk, false);
    key(vk, true);
    if (shift) key(VK_SHIFT, true);
    SendInput((UINT)n, in, sizeof(INPUT));
}

// ---------- поиск элементов управления ----------
static BOOL CALLBACK PadEnumNav(HWND h, LPARAM lp) {
    LONG st = GetWindowLongW(h, GWL_STYLE);
    if (!(st & WS_TABSTOP) || !IsWindowVisible(h) || !IsWindowEnabled(h)) return TRUE;
    std::wstring c = PadCls(h);
    if (c == L"Button" || c == L"Edit" || c == L"ListBox" || c == L"SysListView32" || c == L"ComboBox" ||
        c == L"msctls_trackbar32")
        ((std::vector<HWND>*)lp)->push_back(h);
    return TRUE;
}

static void PadCollect(HWND top, std::vector<HWND>& out) { EnumChildWindows(top, PadEnumNav, (LPARAM)&out); }

// ближайший элемент в нужную сторону (0 вверх, 1 вниз, 2 влево, 3 вправо) - по расположению на экране
static HWND PadNeighbor(HWND top, HWND from, int dir) {
    std::vector<HWND> v;
    PadCollect(top, v);
    RECT fr;
    GetWindowRect(from, &fr);
    long fcx = (fr.left + fr.right) / 2, fcy = (fr.top + fr.bottom) / 2;
    HWND best = nullptr;
    double bestScore = 1e18;
    for (HWND c : v) {
        if (c == from) continue;
        RECT r;
        GetWindowRect(c, &r);
        long cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        double prim, perp;
        if (dir == 0 || dir == 1) {
            if (dir == 0 ? !(cy < fcy - 1) : !(cy > fcy + 1)) continue;
            prim = dir == 0 ? (double)(fr.top - r.bottom) : (double)(r.top - fr.bottom);
            if (prim < 0) prim = 0;
            long gap = IMax((int)(r.left - fr.right), (int)(fr.left - r.right));
            perp = (gap > 0 ? (double)gap : 0.0) + 0.3 * labs(cx - fcx);
        } else {
            if (dir == 2 ? !(cx < fcx - 1) : !(cx > fcx + 1)) continue;
            prim = dir == 2 ? (double)(fr.left - r.right) : (double)(r.left - fr.right);
            if (prim < 0) prim = 0;
            long gap = IMax((int)(r.top - fr.bottom), (int)(fr.top - r.bottom));
            perp = (gap > 0 ? (double)gap : 0.0) + 0.3 * labs(cy - fcy);
        }
        double score = prim + 3.0 * perp;
        if (score < bestScore) { bestScore = score; best = c; }
    }
    return best;
}

static void PadFocus(HWND c) {
    if (!c || !IsWindow(c)) return;
    SetFocus(c);
    std::wstring cls = PadCls(c);
    if (cls == L"SysListView32") {
        int n = ListView_GetItemCount(c);
        int sel = ListView_GetNextItem(c, -1, LVNI_SELECTED);
        if (sel < 0 && n > 0) {
            ListView_SetItemState(c, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            sel = 0;
        }
        if (sel >= 0) ListView_EnsureVisible(c, sel, FALSE);
    }
    HWND p = GetParent(c);
    if (p) {
        InvalidateRect(p, nullptr, FALSE);
        // в редакторе при переходе на кнопку-вкладку она сразу открывается
        if (p == g_edWnd.load()) {
            int id = GetDlgCtrlID(c);
            if (id >= ID_E_TAB1 && id <= ID_E_TAB4 && g_edTab != id - ID_E_TAB1) EdShowTab(id - ID_E_TAB1);
        }
    }
}

// ---------- группы элементов (LB / RB переключают между ними) ----------
static void PadAddZone(std::vector<std::vector<HWND>>& z, std::initializer_list<HWND> l) {
    std::vector<HWND> v;
    for (HWND h : l)
        if (h && IsWindowVisible(h) && IsWindowEnabled(h)) v.push_back(h);
    if (!v.empty()) z.push_back(v);
}

static void PadRowZones(HWND top, std::vector<std::vector<HWND>>& z) {     // по строкам (для диалогов)
    struct It { HWND h; RECT r; };
    std::vector<HWND> v;
    PadCollect(top, v);
    std::vector<It> its;
    for (HWND h : v) { It i; i.h = h; GetWindowRect(h, &i.r); its.push_back(i); }
    std::sort(its.begin(), its.end(), [](const It& a, const It& b) {
        long ay = (a.r.top + a.r.bottom) / 2, by = (b.r.top + b.r.bottom) / 2;
        if (labs(ay - by) > 6) return ay < by;
        return a.r.left < b.r.left;
    });
    long refCy = 0, refH = 0;
    for (const auto& i : its) {
        long cy = (i.r.top + i.r.bottom) / 2, h = i.r.bottom - i.r.top;
        if (z.empty() || labs(cy - refCy) > IMax((int)(refH / 2), S(8))) {
            z.push_back(std::vector<HWND>());
            refCy = cy;
            refH = h;
        }
        z.back().push_back(i.h);
    }
}

static void PadPageZones(std::vector<std::vector<HWND>>& z);   // определена ниже (страница настроек геймпада)

static void PadBuildZones(HWND top, int ctx, std::vector<std::vector<HWND>>& z) {
    if (ctx == PCTX_PAGE) { PadPageZones(z); return; }
    if (ctx == PCTX_MAIN) {
        PadAddZone(z, { g_catList });
        PadAddZone(z, { g_btnCatAdd, g_btnCatRename, g_btnCatDelete, g_btnSettings });
        PadAddZone(z, { g_gameList });
        PadAddZone(z, { g_btnGameAdd, g_btnGameEdit, g_btnGameDelete });
        PadAddZone(z, { g_btnLaunch });
        PadAddZone(z, { g_thumbs });
        PadAddZone(z, { g_btnShotAdd, g_btnShotPaste, g_btnShotDelete });
        return;
    }
    if (ctx == PCTX_EDITOR) {
        PadAddZone(z, { g_ed.tab[0], g_ed.tab[1], g_ed.tab[2], g_ed.tab[3] });
        PadAddZone(z, { g_ed.bSave, g_ed.bSaveAs, g_ed.bApply, g_ed.bClose });
        switch (g_edTab) {
        case 0:
            PadAddZone(z, { g_ed.pList });
            PadAddZone(z, { g_ed.bFolder, g_ed.bBrowse });
            PadAddZone(z, { g_ed.bPApply, g_ed.bPEdit, g_ed.bPPre, g_ed.bPApp });
            break;
        case 1:
            PadAddZone(z, { g_ed.cList });
            PadAddZone(z, { g_ed.bCDel, g_ed.bCUp, g_ed.bCDown, g_ed.bCClr });
            PadAddZone(z, { g_ed.passList });
            break;
        case 2:
            PadAddZone(z, { g_ed.parList });
            PadAddZone(z, { g_ed.track, g_ed.bMinus, g_ed.bPlus });
            PadAddZone(z, { g_ed.bPReset, g_ed.bPResetAll });
            break;
        default:
            PadAddZone(z, { g_ed.cFont, g_ed.cSize });
            PadAddZone(z, { g_ed.bOText, g_ed.bOBg, g_ed.bOLine });
            PadAddZone(z, { g_ed.tPadX });
            PadAddZone(z, { g_ed.tPadY });
            PadAddZone(z, { g_ed.bOReset });
            break;
        }
        return;
    }
    PadRowZones(top, z);
}

static void PadZoneStep(HWND top, int ctx, HWND f, int step) {
    std::vector<std::vector<HWND>> z;
    PadBuildZones(top, ctx, z);
    if (z.empty()) return;
    static std::map<HWND, HWND> last;                          // последний элемент, на котором стояли в группе
    int cur = -1;
    for (size_t i = 0; i < z.size(); ++i)
        for (HWND h : z[i]) if (h == f) cur = (int)i;
    int n = (int)z.size();
    int to = cur < 0 ? 0 : (cur + step + n) % n;
    if (cur >= 0) last[z[cur][0]] = f;
    HWND tgt = z[to][0];
    auto it = last.find(tgt);
    if (it != last.end()) for (HWND h : z[to]) if (h == it->second) tgt = h;
    PadFocus(tgt);
}

// ---------- общие приёмы ----------
static bool PadComboDropped(HWND f) {
    return PadCls(f) == L"ComboBox" && SendMessageW(f, CB_GETDROPPEDSTATE, 0, 0);
}

static bool PadListCanMove(HWND f, int delta) {
    std::wstring c = PadCls(f);
    int cur, n;
    if (c == L"ListBox") {
        cur = (int)SendMessageW(f, LB_GETCURSEL, 0, 0);
        n = (int)SendMessageW(f, LB_GETCOUNT, 0, 0);
        if (cur == LB_ERR) return n > 0;
    } else {
        cur = ListView_GetNextItem(f, -1, LVNI_SELECTED);
        n = ListView_GetItemCount(f);
        if (cur < 0) return n > 0;
    }
    return cur + delta >= 0 && cur + delta < n;
}

static bool PadIsList(const std::wstring& c) { return c == L"ListBox" || c == L"SysListView32"; }

// стрелки без модификатора
static void PadNavDir(HWND top, int ctx, HWND f, int act) {
    int dir = act - PA_UP;                                     // 0 вверх, 1 вниз, 2 влево, 3 вправо
    std::wstring c = PadCls(f);
    if (PadComboDropped(f)) {
        if (dir <= 1) SendMessageW(f, WM_KEYDOWN, dir == 0 ? VK_UP : VK_DOWN, 0);
        return;
    }
    if (c == L"msctls_trackbar32" && dir >= 2) {
        SendMessageW(f, WM_KEYDOWN, dir == 2 ? VK_LEFT : VK_RIGHT, 0);
        return;
    }
    if (PadIsList(c)) {
        bool horizontal = (f == g_thumbs);                    // список скриншотов идёт по горизонтали
        bool along = horizontal ? dir >= 2 : dir <= 1;
        if (along) {
            int delta = (dir == 0 || dir == 2) ? -1 : 1;
            if (PadListCanMove(f, delta)) {
                WPARAM vk = horizontal ? (delta < 0 ? VK_LEFT : VK_RIGHT) : (delta < 0 ? VK_UP : VK_DOWN);
                SendMessageW(f, WM_KEYDOWN, vk, 0);
                if (c == L"SysListView32") {
                    int s = ListView_GetNextItem(f, -1, LVNI_SELECTED);
                    if (s >= 0) ListView_EnsureVisible(f, s, FALSE);
                }
                return;
            }
        }
    }
    HWND n = PadNeighbor(top, f, dir);
    if (n) PadFocus(n);
}

// A + стрелка: переместить категорию / шейдер в цепочке, изменить значение параметра
static void PadChord(int ctx, HWND f, int act) {
    if (ctx == PCTX_MAIN && f == g_catList && (act == PA_UP || act == PA_DOWN)) {
        int sel = (int)SendMessageW(g_catList, LB_GETCURSEL, 0, 0);
        int from = sel - 1;                                    // строка 0 - «Все игры»
        if (from >= 0 && from < (int)g_cats.size()) MoveCategory(from, from + (act == PA_UP ? -1 : 1));
        return;
    }
    if (ctx == PCTX_EDITOR) {
        HWND ed = g_edWnd.load();
        if (f == g_ed.cList && (act == PA_UP || act == PA_DOWN) && ed) {
            int row = ListView_GetNextItem(g_ed.cList, -1, LVNI_SELECTED);
            int to = row + (act == PA_UP ? -1 : 1);
            if (row >= 0 && to >= 0 && to < (int)g_edChain.size()) {
                SendMessageW(ed, WM_COMMAND, MAKEWPARAM(act == PA_UP ? ID_E_C_UP : ID_E_C_DOWN, BN_CLICKED), 0);
                ListView_SetItemState(g_ed.cList, to, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                ListView_EnsureVisible(g_ed.cList, to, FALSE);
            }
            return;
        }
        if (f == g_ed.parList && (act == PA_LEFT || act == PA_RIGHT)) {
            int idx = EdSelParam();
            if (idx >= 0 && idx < (int)g_edParams.size()) {
                const SParam& p = g_edParams[idx];
                float st = p.step > 0 ? p.step : (p.maxv - p.minv) / 100.0f;
                EdSetParam(idx, EdValue(p) + (act == PA_RIGHT ? st : -st));
            }
            return;
        }
        if (f == g_ed.track && (act == PA_LEFT || act == PA_RIGHT)) {
            SendMessageW(f, WM_KEYDOWN, act == PA_LEFT ? VK_LEFT : VK_RIGHT, 0);
            return;
        }
    }
}

static void PadConfirm(int ctx, HWND f) {
    std::wstring c = PadCls(f);
    if (c == L"ComboBox") {
        if (PadComboDropped(f)) SendMessageW(f, WM_KEYDOWN, VK_RETURN, 0);
        else SendMessageW(f, CB_SHOWDROPDOWN, TRUE, 0);
        return;
    }
    if (c == L"Button") { SendMessageW(f, BM_CLICK, 0, 0); return; }
    if (ctx == PCTX_MAIN) {
        if (f == g_catList) { PadFocus(g_gameList); return; }                 // из категорий - к играм
        if (f == g_gameList) { if (!g_curGameId.empty()) LaunchGame(g_curGameId); return; }
        if (f == g_thumbs) { OpenViewer(); return; }
    }
    if (ctx == PCTX_EDITOR && f == g_ed.pList) {
        SendMessageW(g_edWnd.load(), WM_COMMAND, MAKEWPARAM(ID_E_P_APPLY, BN_CLICKED), 0);
        return;
    }
}

// X / Y: «изменить» и «добавить» - по тому, где стоит фокус
static void PadExtra(int ctx, HWND f, int act) {
    bool x = (act == PA_ACTX);
    if (ctx == PCTX_MAIN) {
        int zone = 3;
        if (f == g_catList || f == g_btnCatAdd || f == g_btnCatRename || f == g_btnCatDelete) zone = 0;
        else if (f == g_gameList || f == g_btnGameAdd || f == g_btnGameEdit || f == g_btnGameDelete || f == g_btnLaunch) zone = 1;
        else if (f == g_thumbs || f == g_btnShotAdd || f == g_btnShotPaste || f == g_btnShotDelete) zone = 2;
        if (zone == 0) { if (x) RenameCategory(); else AddCategory(); }
        else if (zone == 1) { if (x) EditGame(); else AddGame(); }
        else if (zone == 2) { if (x) PasteShot(); else AddShotsDialog(); }
        return;
    }
    if (ctx == PCTX_EDITOR) {
        HWND ed = g_edWnd.load();
        if (!ed) return;
        int id;
        if (x) id = f == g_ed.pList ? ID_E_P_EDIT : f == g_ed.cList ? ID_E_C_DEL : f == g_ed.parList ? ID_E_PRESET1 : ID_E_SAVE;
        else id = f == g_ed.pList ? ID_E_P_APP : ID_E_APPLY;
        SendMessageW(ed, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
    }
}

// ---------- страница настроек геймпада (определена ниже) ----------
static void PadPageAction(HWND page, int act, int flags);

// клавиши для системных окон: MessageBox, выбор файла, меню
static void PadKeyEmu(int act) {
    switch (act) {
    case PA_UP: PadSendVk(VK_UP); break;
    case PA_DOWN: PadSendVk(VK_DOWN); break;
    case PA_LEFT: PadSendVk(VK_LEFT); break;
    case PA_RIGHT: PadSendVk(VK_RIGHT); break;
    case PA_CONFIRM: PadSendVk(VK_RETURN); break;
    case PA_BACK: PadSendVk(VK_ESCAPE); break;
    case PA_PREV: PadSendVk(VK_TAB, true); break;
    case PA_NEXT: PadSendVk(VK_TAB); break;
    case PA_PGUP: PadSendVk(VK_PRIOR); break;
    case PA_PGDN: PadSendVk(VK_NEXT); break;
    }
}

static void PadViewerAction(HWND v, int act) {
    switch (act) {
    case PA_LEFT: case PA_UP: case PA_PREV: PostMessageW(v, WM_KEYDOWN, VK_LEFT, 0); break;
    case PA_RIGHT: case PA_DOWN: case PA_NEXT: case PA_CONFIRM: PostMessageW(v, WM_KEYDOWN, VK_RIGHT, 0); break;
    case PA_BACK: PostMessageW(v, WM_KEYDOWN, VK_ESCAPE, 0); break;
    }
}

// окно лаунчера: главное, диалог или редактор шейдеров
static void PadWindowAction(HWND top, int ctx, int act, int flags) {
    HWND f = GetFocus();
    bool inside = f && f != top && IsChild(top, f);
    if (!inside) {                                             // первое нажатие просто ставит фокус
        std::vector<std::vector<HWND>> z;
        PadBuildZones(top, ctx, z);
        if (!z.empty()) PadFocus(z[ctx == PCTX_EDITOR && z.size() > 2 ? 2 : 0][0]);   // в редакторе - сразу в содержимое вкладки
        return;
    }
    bool dropped = PadComboDropped(f);
    switch (act) {
    case PA_UP: case PA_DOWN: case PA_LEFT: case PA_RIGHT:
        if (flags & PADF_CHORD) PadChord(ctx, f, act);
        else PadNavDir(top, ctx, f, act);
        break;
    case PA_CONFIRM:
        PadConfirm(ctx, f);
        break;
    case PA_BACK:
        if (dropped) { SendMessageW(f, WM_KEYDOWN, VK_ESCAPE, 0); break; }
        if (ctx == PCTX_DIALOG) SendMessageW(top, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
        else if (ctx == PCTX_EDITOR) PostMessageW(top, WM_CLOSE, 0, 0);
        else if (ctx == PCTX_MAIN && f != g_catList) PadFocus(g_catList);
        break;
    case PA_PREV: case PA_NEXT:
        if (!dropped) PadZoneStep(top, ctx, f, act == PA_PREV ? -1 : 1);
        break;
    case PA_PGUP: case PA_PGDN:
        if (PadIsList(PadCls(f))) SendMessageW(f, WM_KEYDOWN, act == PA_PGUP ? VK_PRIOR : VK_NEXT, 0);
        break;
    case PA_ACTX: case PA_ACTY:
        if (!dropped) PadExtra(ctx, f, act);
        break;
    case PA_QUICK:
        if (ctx == PCTX_MAIN && !dropped) SettingsDialog();               // быстрый вызов опций лаунчера
        break;
    case PA_LAUNCH:
        if (ctx == PCTX_MAIN && !g_curGameId.empty()) LaunchGame(g_curGameId);
        break;
    case PA_QUICKVIEW:
        if (ctx == PCTX_EDITOR) {                                          // быстрый вызов вкладки «Вид»
            EdShowTab(3);
            PadFocus(g_ed.cFont);
        }
        break;
    }
}

// действия во время игры: открыть редактор шейдеров, скриншот, шейдер вкл/выкл
static void PadGameAction(int act) {
    HWND fg = GetForegroundWindow();
    if (!fg || PadIsOurs(fg)) return;
    bool inGame = CapBelongs(fg) || (g_ovActive && g_ovTarget.load() == fg);
    if (!inGame) return;
    if (act == PA_GAME_EDITOR) {
        if (!g_edWnd.load()) PostMessageW(g_hwnd, WM_OPEN_EDITOR, 0, (LPARAM)fg);
    } else if (act == PA_GAME_SHOT) {
        DoCapture();
    } else if (act == PA_GAME_SHADER) {
        ToggleShaderOnForeground();
    }
}

static void PadHandleEvent(WPARAM w, LPARAM l) {
    (void)l;
    if (!g_padEnabled.load() || g_quitting.load()) return;
    int act = (int)LOWORD(w), flags = (int)HIWORD(w);
    if (act < 0 || act >= PA_COUNT) return;
    if (kPadActs[act].hold) { PadGameAction(act); return; }
    HWND fg = GetForegroundWindow();
    if (!fg || !PadIsOurs(fg) || !IsWindowEnabled(fg)) return;
    std::wstring cls = PadCls(fg);
    if (cls == L"GLMain") PadWindowAction(fg, PCTX_MAIN, act, flags);
    else if (cls == L"GLDialog") PadWindowAction(fg, PCTX_DIALOG, act, flags);
    else if (cls == L"GLShaderEditor") PadWindowAction(fg, PCTX_EDITOR, act, flags);
    else if (cls == L"GLPadPage") PadPageAction(fg, act, flags);
    else if (cls == L"GLViewer") PadViewerAction(fg, act);
    else if (cls == L"GLShaderOverlay") return;
    else PadKeyEmu(act);
}

// ----------------------------------------------------------------------------
//  Страница «Настройки геймпада» (на весь рабочий стол, часть лаунчера)
// ----------------------------------------------------------------------------
struct PadPage {
    HWND wnd = nullptr, list = nullptr, info = nullptr, status = nullptr, lblAct = nullptr, lblBtn = nullptr;
    HWND lblDev = nullptr, cbDev = nullptr, lblPreset = nullptr, cbPreset = nullptr;
    HWND bEnable = nullptr, bRemap = nullptr, bResetOne = nullptr, bWizard = nullptr, bSave = nullptr,
         bResetAll = nullptr, bFolder = nullptr, bClose = nullptr;
    RECT picRc = {}, legRc = {};
    std::vector<int> rowKind;          // для строки списка: >= 0 действие PA_*, -1 заголовок группы, <= -10 пояснение
    std::vector<int> devIds;
    std::vector<std::wstring> presets;
    int selDev = 0;
    int learnAct = -1, learnLg = -1;   // что назначаем сейчас (действие или логическая кнопка в мастере)
    int lastSecs = -1;
    DWORD learnEnd = 0;
    bool wizard = false;
    int wizStep = 0;
    PadProfile wizProf;
    unsigned lastMask = 0xFFFFFFFFu;
};
static PadPage g_pp;
static std::atomic<HWND> g_padPage(nullptr);

enum { ID_PP_LIST = 900, ID_PP_ENABLE, ID_PP_REMAP, ID_PP_RESETONE, ID_PP_WIZARD, ID_PP_SAVE, ID_PP_RESETALL,
       ID_PP_FOLDER, ID_PP_CLOSE, ID_PP_DEV, ID_PP_PRESET, ID_PP_INFO, ID_PP_STATUS, ID_PP_LBL };
static const UINT_PTR kPpTimer = 31;

static const wchar_t* const kWizText[LG_COUNT] = {
    L"A  (нижняя кнопка; на PlayStation \u2715 крестик)",
    L"B  (правая кнопка; на PlayStation \u25CB круг)",
    L"X  (левая кнопка; на PlayStation \u25A1 квадрат)",
    L"Y  (верхняя кнопка; на PlayStation \u25B3 треугольник)",
    L"LB / L1  (левый бампер)", L"RB / R1  (правый бампер)",
    L"LT / L2  (левый курок)", L"RT / R2  (правый курок)",
    L"нажатие левого стика (L3)", L"нажатие правого стика (R3)",
    L"Select / Back / Share", L"Start / Menu / Options",
    L"крестовина \u2191 вверх", L"крестовина \u2193 вниз", L"крестовина \u2190 влево", L"крестовина \u2192 вправо" };

static void PadPageStatus(const std::wstring& t) {
    if (g_pp.status) SetWindowTextW(g_pp.status, t.c_str());
}

static bool PadPageCur(PadInfo& di, PadProfile& pr) {
    std::vector<PadInfo> infos = PadGetInfos();
    if (infos.empty()) return false;
    const PadInfo* pick = nullptr;
    for (const auto& i : infos) if (i.id == g_pp.selDev) pick = &i;
    if (!pick) for (const auto& i : infos) if (i.id == g_padLastId.load()) pick = &i;
    if (!pick) pick = &infos[0];
    di = *pick;
    g_pp.selDev = di.id;
    return PadGetProfile(di.key, pr);
}

static std::wstring PadGetAssoc(const std::wstring& key) {
    std::lock_guard<std::mutex> lk(g_padMx);
    auto it = g_padAssoc.find(key);
    return it == g_padAssoc.end() ? std::wstring() : it->second;
}

static std::wstring PadSecsText(int ms) {
    wchar_t b[24];
    if (ms % 1000 == 0) swprintf_s(b, L"%d", ms / 1000);
    else swprintf_s(b, L"%.1f", ms / 1000.0);
    return b;
}

// ---------- список действий ----------
static std::wstring PadRowText(const PadProfile& pr, int act) {
    if (g_pp.learnAct == act) {
        int ms = (int)(g_pp.learnEnd - GetTickCount());
        int secs = ms > 0 ? (ms + 999) / 1000 : 0;
        return TR(L"Нажмите кнопку на геймпаде…  (") + std::to_wstring(secs) + L")";
    }
    std::wstring t = PadBindText(pr, pr.bind[act]);
    if (kPadActs[act].hold && !pr.bind[act].empty()) t += TR(L"   (удерживать ") + PadSecsText(g_padHoldMs.load()) + TR(L" с)");
    return t;
}

static std::wstring PadDerivedText(const PadProfile& pr, int d) {
    if (pr.bind[PA_MOD].empty()) return TR(L"не назначено");
    return PadBindText(pr, pr.bind[PA_MOD]) + L" + " + kPadDerived[d].dirs;
}

static void PadPageFillList() {
    if (!g_pp.list) return;
    PadInfo di;
    PadProfile pr;
    bool have = PadPageCur(di, pr);
    int keepKind = -2;
    int cur = ListView_GetNextItem(g_pp.list, -1, LVNI_SELECTED);
    if (cur >= 0 && cur < (int)g_pp.rowKind.size()) keepKind = g_pp.rowKind[cur];

    SendMessageW(g_pp.list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_pp.list);
    g_pp.rowKind.clear();
    int row = 0, selRow = -1;
    for (int g = 0; g < 4; ++g) {
        LvAdd(g_pp.list, row++, { TR(kPadGroups[g]), L"" }, (LPARAM)-1);
        g_pp.rowKind.push_back(-1);
        for (int a = 0; a < PA_COUNT; ++a) {
            if (kPadActs[a].group != g) continue;
            LvAdd(g_pp.list, row, { TR(kPadActs[a].name), have ? PadRowText(pr, a) : std::wstring(L"—") }, (LPARAM)a);
            if (a == keepKind) selRow = row;
            g_pp.rowKind.push_back(a);
            ++row;
        }
        for (int d = 0; d < kPadDerivedCount; ++d) {
            if (kPadDerived[d].group != g) continue;
            LvAdd(g_pp.list, row, { TR(kPadDerived[d].name), have ? PadDerivedText(pr, d) : std::wstring(L"—") }, (LPARAM)(-10 - d));
            if (keepKind == -10 - d) selRow = row;
            g_pp.rowKind.push_back(-10 - d);
            ++row;
        }
    }
    if (selRow < 0) selRow = 1;
    ListView_SetItemState(g_pp.list, selRow, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    SendMessageW(g_pp.list, WM_SETREDRAW, TRUE, 0);
    ListView_EnsureVisible(g_pp.list, selRow, FALSE);
    InvalidateRect(g_pp.list, nullptr, TRUE);
}

static void PadPageUpdateRow(int act) {                        // обновить одну строку (обратный отсчёт и т.п.)
    PadInfo di;
    PadProfile pr;
    if (!g_pp.list || !PadPageCur(di, pr)) return;
    for (size_t i = 0; i < g_pp.rowKind.size(); ++i)
        if (g_pp.rowKind[i] == act) {
            std::wstring t = PadRowText(pr, act);
            ListView_SetItemText(g_pp.list, (int)i, 1, const_cast<LPWSTR>(t.c_str()));
        }
}

static bool PadPageListMove(int delta) {
    HWND l = g_pp.list;
    int n = ListView_GetItemCount(l);
    int i = ListView_GetNextItem(l, -1, LVNI_SELECTED);
    if (i < 0) i = delta > 0 ? -1 : n;
    for (;;) {
        i += delta;
        if (i < 0 || i >= n) return false;
        if (g_pp.rowKind[i] != -1) break;                      // заголовки групп пропускаем
    }
    ListView_SetItemState(l, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(l, i, FALSE);
    return true;
}

static int PadPageSelKind() {
    int row = ListView_GetNextItem(g_pp.list, -1, LVNI_SELECTED);
    if (row < 0 || row >= (int)g_pp.rowKind.size()) return -1;
    return g_pp.rowKind[row];
}

// ---------- рисунок геймпада ----------
static void PadRoundPath(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = r * 2;
    p.AddArc(x, y, d, d, 180.0f, 90.0f);
    p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

static unsigned PadSelMask(const PadProfile& pr, int kind, int learnLg) {
    unsigned m = 0;
    auto add = [&](const std::vector<PadRaw>& v) {
        for (const auto& r : v) {
            int g = PadLgOfRaw(pr.layout, r);
            if (g >= 0 && g < LG_COUNT) m |= 1u << g;
            else if (g >= 100) m |= 1u << (16 + g - 100);
        }
    };
    if (kind >= 0 && kind < PA_COUNT) add(pr.bind[kind]);
    else if (kind <= -10) add(pr.bind[PA_MOD]);
    if (learnLg >= 0) m |= 1u << learnLg;
    return m;
}

static void PadDrawPad(HDC dc, const RECT& rc, int family, bool have, unsigned liveMask, unsigned selMask) {
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    float pad = (float)S(10);
    float w = (float)(rc.right - rc.left) - 2 * pad, h = (float)(rc.bottom - rc.top) - 2 * pad;
    float sc = fminf(w / 360.0f, h / 240.0f);
    if (sc <= 0.05f) return;
    g.TranslateTransform(rc.left + pad + (w - 360 * sc) / 2, rc.top + pad + (h - 240 * sc) / 2);
    g.ScaleTransform(sc, sc);

    auto C = [](int r, int gg, int b, int a = 255) { return Color((BYTE)a, (BYTE)r, (BYTE)gg, (BYTE)b); };
    Color accent = C(GetRValue(g_th.sel), GetGValue(g_th.sel), GetBValue(g_th.sel));
    Color body = !have ? C(92, 94, 102) : family == PF_PS ? C(232, 234, 242) : family == PF_NINTENDO ? C(72, 74, 82) : C(56, 58, 66);
    Color edge = family == PF_PS && have ? C(150, 156, 172) : C(24, 24, 30);
    Color btnBase = family == PF_PS && have ? C(200, 204, 216) : C(34, 35, 42);
    Color txt = family == PF_PS && have ? C(60, 62, 72) : C(225, 228, 236);
    Color hot = C(255, 214, 64);

    // корпус: сначала толстая обводка всех частей, потом заливка (получается общий контур)
    {
        Pen op(edge, 5.0f);
        SolidBrush bb(body);
        const float el[3][4] = { { 62, 58, 236, 118 }, { 14, 92, 118, 138 }, { 228, 92, 118, 138 } };
        for (int i = 0; i < 3; ++i) g.DrawEllipse(&op, el[i][0], el[i][1], el[i][2], el[i][3]);
        for (int i = 0; i < 3; ++i) g.FillEllipse(&bb, el[i][0], el[i][1], el[i][2], el[i][3]);
    }

    FontFamily ffA(g_fontName.c_str());
    FontFamily ffB(L"Segoe UI");
    const FontFamily* ff = ffA.GetLastStatus() == Ok ? &ffA : &ffB;
    Font f11(ff, 11.0f, FontStyleBold, UnitPixel), f9(ff, 9.0f, FontStyleBold, UnitPixel), f8(ff, 8.0f, FontStyleRegular, UnitPixel);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    SolidBrush tb(txt);
    SolidBrush darkTxt(C(30, 30, 30));

    auto isLive = [&](int lg) { return ((liveMask >> lg) & 1u) != 0; };
    auto isSel = [&](int lg) { return ((selMask >> lg) & 1u) != 0; };

    auto rrBtn = [&](float x, float y, float bw, float bh, float r, int lg, const wchar_t* label, const Font* font) {
        GraphicsPath p;
        PadRoundPath(p, x, y, bw, bh, r);
        SolidBrush fb(isLive(lg) ? hot : btnBase);
        g.FillPath(&fb, &p);
        Pen ep(edge, 1.2f);
        g.DrawPath(&ep, &p);
        if (isSel(lg)) { Pen ap(accent, 3.0f); g.DrawPath(&ap, &p); }
        if (label && *label) g.DrawString(label, -1, font, RectF(x, y, bw, bh), &sf, isLive(lg) ? &darkTxt : &tb);
    };
    auto circBtn = [&](float cx, float cy, float r, int lg) {
        SolidBrush fb(isLive(lg) ? hot : btnBase);
        g.FillEllipse(&fb, cx - r, cy - r, 2 * r, 2 * r);
        Pen ep(edge, 1.2f);
        g.DrawEllipse(&ep, cx - r, cy - r, 2 * r, 2 * r);
        if (isSel(lg)) { Pen ap(accent, 3.0f); g.DrawEllipse(&ap, cx - r, cy - r, 2 * r, 2 * r); }
    };

    // бамперы и курки
    rrBtn(60, 40, 78, 17, 6, LG_LB, PadLgName(LG_LB, family).c_str(), &f9);
    rrBtn(222, 40, 78, 17, 6, LG_RB, PadLgName(LG_RB, family).c_str(), &f9);
    rrBtn(70, 14, 58, 22, 7, LG_LT, PadLgName(LG_LT, family).c_str(), &f9);
    rrBtn(232, 14, 58, 22, 7, LG_RT, PadLgName(LG_RT, family).c_str(), &f9);

    // крестовина
    rrBtn(91, 92, 18, 24, 4, LG_UP, L"", &f9);
    rrBtn(91, 134, 18, 24, 4, LG_DOWN, L"", &f9);
    rrBtn(66, 117, 24, 18, 4, LG_LEFT, L"", &f9);
    rrBtn(110, 117, 24, 18, 4, LG_RIGHT, L"", &f9);
    { SolidBrush cb(btnBase); g.FillRectangle(&cb, 91.0f, 115.0f, 18.0f, 20.0f); }

    // кнопки справа: A внизу, B справа, X слева, Y сверху
    const float fx = 262, fy = 112, fo = 23, fr = 12.5f;
    circBtn(fx, fy + fo, fr, LG_A);
    circBtn(fx + fo, fy, fr, LG_B);
    circBtn(fx - fo, fy, fr, LG_X);
    circBtn(fx, fy - fo, fr, LG_Y);
    const float px[4] = { fx, fx + fo, fx - fo, fx };
    const float py[4] = { fy + fo, fy, fy, fy - fo };
    for (int lg = LG_A; lg <= LG_Y; ++lg) {
        float cx = px[lg], cy = py[lg];
        bool live = isLive(lg);
        if (family == PF_PS) {
            Color cc = lg == LG_A ? C(100, 150, 235) : lg == LG_B ? C(240, 90, 90) : lg == LG_X ? C(225, 130, 200) : C(70, 190, 140);
            Pen sp(live ? C(30, 30, 30) : cc, 2.2f);
            if (lg == LG_A) { g.DrawLine(&sp, cx - 5, cy - 5, cx + 5, cy + 5); g.DrawLine(&sp, cx - 5, cy + 5, cx + 5, cy - 5); }
            else if (lg == LG_B) g.DrawEllipse(&sp, cx - 5.5f, cy - 5.5f, 11.0f, 11.0f);
            else if (lg == LG_X) g.DrawRectangle(&sp, cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
            else { PointF t[3] = { PointF(cx, cy - 6), PointF(cx + 6, cy + 4.5f), PointF(cx - 6, cy + 4.5f) }; g.DrawPolygon(&sp, t, 3); }
        } else {
            Color cc = (family == PF_XBOX || !have)
                           ? (lg == LG_A ? C(76, 190, 90) : lg == LG_B ? C(235, 70, 60) : lg == LG_X ? C(40, 140, 235) : C(250, 205, 40))
                           : C(225, 228, 236);
            SolidBrush lb(live ? C(30, 30, 30) : cc);
            g.DrawString(PadLgName(lg, family).c_str(), -1, &f11, RectF(cx - fr, cy - fr, 2 * fr, 2 * fr), &sf, &lb);
        }
    }

    // стики: нажатие стика и отклонение влево/вправо/вверх/вниз
    auto stick = [&](float cx, float cy, int lg, bool left) {
        const float r = 19;
        circBtn(cx, cy, r, lg);
        float ox = 0, oy = 0;
        if (left) {
            if ((liveMask >> (16 + PAD_STK_L)) & 1u) ox = -7;
            if ((liveMask >> (16 + PAD_STK_R)) & 1u) ox = 7;
            if ((liveMask >> (16 + PAD_STK_U)) & 1u) oy = -7;
            if ((liveMask >> (16 + PAD_STK_D)) & 1u) oy = 7;
        }
        SolidBrush ib(C(GetRValue(g_th.sel), GetGValue(g_th.sel), GetBValue(g_th.sel), (ox || oy) ? 255 : 90));
        g.FillEllipse(&ib, cx + ox - 10, cy + oy - 10, 20.0f, 20.0f);
        if (left && (selMask >> 16) & 0xFu) { Pen ap(accent, 3.0f); g.DrawEllipse(&ap, cx - r - 4, cy - r - 4, 2 * r + 8, 2 * r + 8); }
    };
    stick(142, 168, LG_LS, true);
    stick(218, 168, LG_RS, false);

    // Select / Start
    rrBtn(150, 98, 26, 11, 5, LG_SELECT, L"", &f8);
    rrBtn(184, 98, 26, 11, 5, LG_START, L"", &f8);
    g.DrawString(L"Select", -1, &f8, RectF(140, 110, 46, 12), &sf, &tb);
    g.DrawString(L"Start", -1, &f8, RectF(174, 110, 46, 12), &sf, &tb);
}

// ---------- обозначения кнопок ----------
static void PadPaintLegend(HDC dc, const RECT& rc) {
    int saved = SaveDC(dc);
    IntersectClipRect(dc, rc.left, rc.top, rc.right, rc.bottom);
    SetBkMode(dc, TRANSPARENT);
    int x = rc.left + S(14), y = rc.top + S(10), rowH = g_fontH + S(5);
    int cw = (rc.right - rc.left - S(28)) / 3;

    SelectObject(dc, g_fontBold);
    SetTextColor(dc, g_th.text);
    RECT t = { x, y, rc.right - S(10), y + rowH };
    DrawTextW(dc, TR(L"Обозначения кнопок"), -1, &t, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
    y += rowH + S(4);

    const wchar_t* heads[3] = { L"Xbox", L"PlayStation", L"Nintendo" };
    SetTextColor(dc, g_th.sel);
    for (int c = 0; c < 3; ++c) {
        RECT r = { x + c * cw, y, x + (c + 1) * cw, y + rowH };
        DrawTextW(dc, heads[c], -1, &r, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
    }
    y += rowH;
    HPEN pen = CreatePen(PS_SOLID, 1, g_th.border);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, x, y, nullptr);
    LineTo(dc, rc.right - S(14), y);
    SelectObject(dc, op);
    DeleteObject(pen);
    y += S(3);

    SelectObject(dc, g_font);
    SetTextColor(dc, g_th.text);
    static const wchar_t* const psNote[4] = { L"  крестик", L"  круг", L"  квадрат", L"  треугольник" };
    for (int lg = 0; lg < 12; ++lg) {
        for (int c = 0; c < 3; ++c) {
            int fam = c == 0 ? PF_XBOX : c == 1 ? PF_PS : PF_NINTENDO;
            std::wstring s = PadLgName(lg, fam);
            if (c == 1 && lg < 4) s += TR(psNote[lg]);
            RECT r = { x + c * cw, y, x + (c + 1) * cw, y + rowH };
            DrawTextW(dc, s.c_str(), -1, &r, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        y += rowH;
        if (y > rc.bottom) break;
    }
    y += S(6);
    SetTextColor(dc, g_th.hint);
    RECT hr = { x, y, rc.right - S(14), rc.bottom - S(6) };
    DrawTextW(dc,
              TR(L"Select, затем в течение 5 секунд нажмите кнопку на геймпаде \u2014 так переназначается выбранная строка.\n"
              L"Зажатая кнопка (по умолчанию A) вместе с крестовиной двигает категории и шейдеры и меняет значения."),
              -1, &hr, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    RestoreDC(dc, saved);
}

static std::wstring PadPageInfoText(bool have, const PadInfo& di, const PadProfile& pr) {
    std::wstring autoDir;
    {
        std::lock_guard<std::mutex> lk(g_padMx);
        autoDir = g_padAutoUsed;
    }
    std::wstring ac = TR(L"Папка RetroArch autoconfig: ") +
                      (autoDir.empty() ? std::wstring(TR(L"не найдена (нажмите «Папка RetroArch autoconfig…»)")) : autoDir);
    if (!have)
        return TR(L"Геймпад не обнаружен.\r\nПодключите геймпад \u2014 он определится автоматически (XInput и DirectInput).\r\n\r\n") + ac;
    std::wstring s = TR(L"Геймпад: ") + di.name + L"\r\n";
    if (di.kind == PAD_DRV_XINPUT) s += TR(L"Подключение: XInput (Xbox 360 / One)\r\n");
    else s += TR(L"Подключение: DirectInput   VID ") + PadHex4(di.vid, true) + L"  PID " + PadHex4(di.pid, true) + L"\r\n";
    s += TR(L"Тип: ");
    s += pr.family == PF_XBOX ? L"Xbox" : pr.family == PF_PS ? L"PlayStation" : pr.family == PF_NINTENDO ? L"Nintendo" : TR(L"неизвестный геймпад");
    s += TR(L"\r\nРаскладка: ") + pr.source + TR(L"\r\nПресет: ") + pr.name + L"\r\n" + ac;
    if (!pr.known)
        s += TR(L"\r\n\r\n\u26A0 Для этого геймпада нет настроек. Нажмите «Мастер: назначить все кнопки…» и нажимайте кнопки по очереди.");
    return s;
}

static void PadPageFillCombos() {
    if (!g_pp.cbDev) return;
    std::vector<PadInfo> infos = PadGetInfos();
    PadInfo cur;
    PadProfile pr;
    bool have = PadPageCur(cur, pr);
    SendMessageW(g_pp.cbDev, CB_RESETCONTENT, 0, 0);
    g_pp.devIds.clear();
    int sel = 0;
    for (const auto& i : infos) {
        std::wstring n = i.name + (i.kind == PAD_DRV_XINPUT ? L"   [XInput]" : L"   [DirectInput]");
        SendMessageW(g_pp.cbDev, CB_ADDSTRING, 0, (LPARAM)n.c_str());
        if (have && i.id == cur.id) sel = (int)g_pp.devIds.size();
        g_pp.devIds.push_back(i.id);
    }
    if (infos.empty()) SendMessageW(g_pp.cbDev, CB_ADDSTRING, 0, (LPARAM)TR(L"(геймпад не подключён)"));
    SendMessageW(g_pp.cbDev, CB_SETCURSEL, sel, 0);
    EnableWindow(g_pp.cbDev, !infos.empty());

    SendMessageW(g_pp.cbPreset, CB_RESETCONTENT, 0, 0);
    g_pp.presets = PadListPresets();
    SendMessageW(g_pp.cbPreset, CB_ADDSTRING, 0, (LPARAM)TR(L"Авто (RetroArch autoconfig или встроенная раскладка)"));
    int psel = 0;
    std::wstring assoc = have ? PadGetAssoc(cur.key) : std::wstring();
    for (size_t k = 0; k < g_pp.presets.size(); ++k) {
        SendMessageW(g_pp.cbPreset, CB_ADDSTRING, 0, (LPARAM)g_pp.presets[k].c_str());
        if (!assoc.empty() && lstrcmpiW(assoc.c_str(), g_pp.presets[k].c_str()) == 0) psel = (int)k + 1;
    }
    SendMessageW(g_pp.cbPreset, CB_SETCURSEL, psel, 0);
    EnableWindow(g_pp.cbPreset, have);
}

static void PadPageRefreshAll() {
    if (!g_pp.wnd) return;
    PadInfo di;
    PadProfile pr;
    bool have = PadPageCur(di, pr);
    PadPageFillCombos();
    PadPageFillList();
    SetWindowTextW(g_pp.info, PadPageInfoText(have, di, pr).c_str());
    SetWindowTextW(g_pp.bEnable, ToggleText(g_padEnabled.load(), TR(L"Управление геймпадом включено")).c_str());
    for (HWND b : { g_pp.bRemap, g_pp.bResetOne, g_pp.bWizard, g_pp.bSave, g_pp.bResetAll }) EnableWindow(b, have);
    g_pp.lastMask = 0xFFFFFFFFu;
    InvalidateRect(g_pp.wnd, nullptr, FALSE);
}

static void PadPageLayout() {
    if (!g_pp.wnd) return;
    RECT rc;
    GetClientRect(g_pp.wnd, &rc);
    int W = rc.right, H = rc.bottom;
    int M = S(16), G = S(8);
    int rowH = IMax(g_fontH + S(12), S(30));
    int btnH = rowH + S(4);
    int lw = IMax(S(640), W * 58 / 100);                       // левая колонка: рисунок и список
    int picW = IMin(S(420), lw - M);
    int picH = picW * 2 / 3;
    g_pp.picRc = { M, M, M + picW, M + picH };
    int infoX = M + picW + M;
    MoveWindow(g_pp.info, infoX, M, IMax(S(120), lw - infoX), picH, TRUE);

    int statusH = IMax(S(44), 2 * g_fontH + S(10));
    int listTop = M + picH + M + rowH;
    int colW0 = (lw - M) * 62 / 100;
    MoveWindow(g_pp.lblAct, M + S(8), listTop - rowH, colW0, rowH, TRUE);
    MoveWindow(g_pp.lblBtn, M + colW0, listTop - rowH, lw - M - colW0, rowH, TRUE);
    int listH = IMax(S(120), H - listTop - statusH - 2 * M);
    MoveWindow(g_pp.list, M, listTop, lw - M, listH, TRUE);
    {
        RECT lc;
        GetClientRect(g_pp.list, &lc);
        int total = lc.right - lc.left;
        ListView_SetColumnWidth(g_pp.list, 0, total * 62 / 100);
        ListView_SetColumnWidth(g_pp.list, 1, total - total * 62 / 100);
    }
    MoveWindow(g_pp.status, M, H - M - statusH, W - 2 * M, statusH, TRUE);

    int x0 = lw + M, rw = W - x0 - M;
    int y = M + IMax(S(44), g_titleH + S(8));
    MoveWindow(g_pp.lblDev, x0, y, rw, rowH, TRUE);
    y += rowH;
    MoveWindow(g_pp.cbDev, x0, y, rw, rowH * 8, TRUE);
    y += rowH + G;
    MoveWindow(g_pp.lblPreset, x0, y, rw, rowH, TRUE);
    y += rowH;
    MoveWindow(g_pp.cbPreset, x0, y, rw, rowH * 10, TRUE);
    y += rowH + G * 2;
    HWND bs[8] = { g_pp.bEnable, g_pp.bRemap, g_pp.bResetOne, g_pp.bWizard, g_pp.bSave, g_pp.bResetAll, g_pp.bFolder, g_pp.bClose };
    for (HWND b : bs) {
        MoveWindow(b, x0, y, rw, btnH, TRUE);
        y += btnH + G;
    }
    int legBottom = H - M - statusH - M;
    g_pp.legRc = { x0, y, x0 + rw, IMax(y, legBottom) };
    InvalidateRect(g_pp.wnd, nullptr, FALSE);
}

// ---------- переназначение ----------
static void PadPageCancelLearn(const std::wstring& msg) {
    g_padLearnOn = false;
    int a = g_pp.learnAct;
    g_pp.learnAct = -1;
    g_pp.learnLg = -1;
    g_pp.wizard = false;
    if (a >= 0) PadPageUpdateRow(a);
    if (!msg.empty()) PadPageStatus(msg);
    InvalidateRect(g_pp.wnd, &g_pp.picRc, FALSE);
}

static void PadPageBeginLearn(int act) {
    PadInfo di;
    PadProfile pr;
    if (!PadPageCur(di, pr)) { PadPageStatus(TR(L"Геймпад не подключён.")); return; }
    if (g_pp.learnAct >= 0 || g_pp.learnLg >= 0) PadPageCancelLearn(L"");
    g_pp.learnAct = act;
    g_pp.learnLg = -1;
    g_pp.learnEnd = GetTickCount() + 5000;
    g_pp.lastSecs = -1;
    g_padLearnDev = di.id;
    g_padLearnOn = true;
    PadPageStatus(LQ() + std::wstring(TR(kPadActs[act].name)) + TR(L"»: нажмите нужную кнопку на геймпаде в течение 5 секунд (Esc на клавиатуре \u2014 отмена)."));
    PadPageUpdateRow(act);
    InvalidateRect(g_pp.wnd, &g_pp.picRc, FALSE);
}

static void PadPageRemapSelected() {
    int k = PadPageSelKind();
    if (k >= 0) PadPageBeginLearn(k);
    else if (k <= -10)
        PadPageStatus(TR(L"Эта строка зависит от кнопки «Зажать, чтобы двигать и менять значения» \u2014 переназначьте её, и строка изменится сама."));
}

static void PadPageWizardStep() {
    PadInfo di;
    PadProfile pr;
    if (!PadPageCur(di, pr)) { PadPageCancelLearn(TR(L"Геймпад не подключён.")); return; }
    if (g_pp.wizStep >= LG_COUNT) {                            // всё назначено: собираем профиль
        PadProfile p = g_pp.wizProf;
        PadDefaultBindings(p);
        p.known = true;
        p.source = TR(L"назначено вручную");
        p.name = PadAutoPresetName(di.kind == PAD_DRV_XINPUT, di.vid, di.pid, di.name);
        PadCommitProfile(di.key, p);
        PadPageCancelLearn(TR(L"Готово: кнопки геймпада назначены и сохранены в пресет «") + p.name + RQ() + std::wstring(L"."));
        PadPageRefreshAll();
        return;
    }
    g_pp.learnLg = g_pp.wizStep;
    g_pp.learnAct = -1;
    g_pp.learnEnd = GetTickCount() + 8000;
    g_pp.lastSecs = -1;
    g_padLearnDev = di.id;
    g_padLearnOn = true;
    wchar_t pre[48];
    swprintf_s(pre, TR(L"Шаг %d из %d: нажмите "), g_pp.wizStep + 1, (int)LG_COUNT);
    PadPageStatus(std::wstring(pre) + TR(kWizText[g_pp.wizStep]) + TR(L"   (если кнопки нет \u2014 подождите, шаг пропустится)"));
    InvalidateRect(g_pp.wnd, &g_pp.picRc, FALSE);
}

static void PadPageStartWizard() {
    PadInfo di;
    PadProfile pr;
    if (!PadPageCur(di, pr)) { PadPageStatus(TR(L"Геймпад не подключён.")); return; }
    g_pp.wizProf = pr;
    for (int g = 0; g < LG_COUNT; ++g) g_pp.wizProf.layout.lg[g] = PadRaw();
    g_pp.wizard = true;
    g_pp.wizStep = 0;
    PadPageWizardStep();
}

static std::wstring PadConflictNote(const PadProfile& pr, int act, const PadRaw& r) {
    std::wstring names;
    for (int b = 0; b < PA_COUNT; ++b) {
        if (b == act || kPadActs[b].hold != kPadActs[act].hold) continue;
        bool pair = (act == PA_CONFIRM && b == PA_MOD) || (act == PA_MOD && b == PA_CONFIRM) ||
                    (act == PA_QUICK && b == PA_QUICKVIEW) || (act == PA_QUICKVIEW && b == PA_QUICK) ||
                    (act == PA_LAUNCH && b == PA_QUICKVIEW) || (act == PA_QUICKVIEW && b == PA_LAUNCH);
        if (pair) continue;
        for (const auto& x : pr.bind[b])
            if (x == r) { names += (names.empty() ? std::wstring(LQ()) : std::wstring(RQ()) + L", " + LQ()) + std::wstring(TR(kPadActs[b].name)); break; }
    }
    return names.empty() ? std::wstring() : TR(L"  Внимание: эта кнопка уже занята: ") + names + RQ() + std::wstring(L".");
}

static void PadOnLearned(WPARAM w, LPARAM l) {
    if (!g_padPage.load() || (g_pp.learnAct < 0 && g_pp.learnLg < 0)) return;
    PadRaw r = PadRawDecode((int)w);
    PadInfo di;
    PadProfile pr;
    if (!PadGetInfoById((int)l, di) || !PadGetProfile(di.key, pr)) { PadPageCancelLearn(TR(L"Геймпад отключился.")); return; }
    g_pp.selDev = di.id;

    if (g_pp.learnAct >= 0) {
        int a = g_pp.learnAct;
        g_pp.learnAct = -1;
        pr.bind[a].assign(1, r);
        std::wstring note = PadConflictNote(pr, a, r);
        PadCommitProfile(di.key, pr);
        PadPageFillList();
        PadPageStatus(TR(L"Назначено: «") + std::wstring(TR(kPadActs[a].name)) + RQ() + std::wstring(L" \u2192 ") + PadBindText(pr, pr.bind[a]) + L"." + note);
        InvalidateRect(g_pp.wnd, &g_pp.picRc, FALSE);
        return;
    }
    // мастер: назначаем логическую кнопку
    int lg = g_pp.learnLg;
    for (int g = 0; g < LG_COUNT; ++g)
        if (g != lg && g_pp.wizProf.layout.lg[g] == r) {       // этот вход уже занят предыдущим шагом
            PadPageStatus(TR(L"Эта кнопка уже назначена на другой шаг. Нажмите другую: ") + std::wstring(TR(kWizText[lg])));
            g_padLearnOn = true;
            g_pp.learnEnd = GetTickCount() + 8000;
            return;
        }
    g_pp.wizProf.layout.lg[lg] = r;
    ++g_pp.wizStep;
    PadPageWizardStep();
}

// ---------- действия геймпада на странице ----------
static void PadPageClose();

static void PadPageAction(HWND page, int act, int flags) {
    if (g_pp.learnAct >= 0 || g_pp.learnLg >= 0) return;
    HWND f = GetFocus();
    bool inside = f && f != page && IsChild(page, f);
    if (!inside) {
        PadFocus(g_pp.list);
        return;
    }
    if (act == PA_QUICK) { PadPageRemapSelected(); return; }  // Select: переназначить выбранную строку
    if (act == PA_BACK && !PadComboDropped(f)) { PadPageClose(); return; }
    if (f == g_pp.list) {
        switch (act) {
        case PA_UP: case PA_DOWN:
            if (flags & PADF_CHORD) return;
            if (!PadPageListMove(act == PA_UP ? -1 : 1) && act == PA_DOWN) {
                HWND n = PadNeighbor(page, f, 1);
                if (n) PadFocus(n);
            }
            return;
        case PA_PGUP: case PA_PGDN:
            for (int i = 0; i < 8; ++i) if (!PadPageListMove(act == PA_PGUP ? -1 : 1)) break;
            return;
        case PA_CONFIRM:
            PadPageRemapSelected();
            return;
        default:
            break;
        }
    }
    bool dropped = PadComboDropped(f);
    switch (act) {
    case PA_UP: case PA_DOWN: case PA_LEFT: case PA_RIGHT:
        if (!(flags & PADF_CHORD)) PadNavDir(page, PCTX_PAGE, f, act);
        break;
    case PA_CONFIRM:
        PadConfirm(PCTX_PAGE, f);
        break;
    case PA_BACK:
        if (dropped) SendMessageW(f, WM_KEYDOWN, VK_ESCAPE, 0);
        break;
    case PA_PREV: case PA_NEXT:
        if (!dropped) PadZoneStep(page, PCTX_PAGE, f, act == PA_PREV ? -1 : 1);
        break;
    default:
        break;
    }
}

static void PadPageZones(std::vector<std::vector<HWND>>& z) {
    PadAddZone(z, { g_pp.list });
    PadAddZone(z, { g_pp.cbDev, g_pp.cbPreset });
    PadAddZone(z, { g_pp.bEnable, g_pp.bRemap, g_pp.bResetOne, g_pp.bWizard });
    PadAddZone(z, { g_pp.bSave, g_pp.bResetAll, g_pp.bFolder, g_pp.bClose });
}

static void PadPageClose() {
    if (g_pp.wnd) DestroyWindow(g_pp.wnd);
}

// ---------- кнопки страницы ----------
static void PadPageOnCommand(int id, int code) {
    PadInfo di;
    PadProfile pr;
    bool have = PadPageCur(di, pr);
    switch (id) {
    case ID_PP_ENABLE:
        g_padEnabled = !g_padEnabled.load();
        PadSaveSettings();
        PadPageRefreshAll();
        PadPageStatus(g_padEnabled.load() ? TR(L"Управление геймпадом включено.") : TR(L"Управление геймпадом выключено: геймпады игнорируются."));
        break;
    case ID_PP_REMAP:
        PadPageRemapSelected();
        break;
    case ID_PP_RESETONE: {
        int k = PadPageSelKind();
        if (!have || k < 0) { PadPageStatus(TR(L"Выберите в списке действие, которое нужно сбросить.")); break; }
        PadProfile def = pr;
        PadDefaultBindings(def);
        pr.bind[k] = def.bind[k];
        PadCommitProfile(di.key, pr);
        PadPageFillList();
        PadPageStatus(LQ() + std::wstring(TR(kPadActs[k].name)) + TR(L"»: возвращено значение по умолчанию."));
        break;
    }
    case ID_PP_WIZARD:
        PadPageStartWizard();
        break;
    case ID_PP_SAVE: {
        if (!have) break;
        std::wstring name;
        if (!InputDialog(TR(L"Сохранить пресет геймпада"), TR(L"Название пресета:"), pr.name, name)) break;
        name = PadSafeFileName(name);
        if (name.empty()) break;
        if (FileExists(PadPresetPath(name)) && lstrcmpiW(name.c_str(), pr.name.c_str()) != 0 &&
            MessageBoxW(g_pp.wnd, (TR(L"Пресет «") + name + TR(L"» уже есть. Заменить?")).c_str(), kAppTitle, MB_YESNO | MB_ICONQUESTION) != IDYES)
            break;
        pr.name = name;
        PadCommitProfile(di.key, pr);
        PadPageRefreshAll();
        PadPageStatus(TR(L"Пресет «") + name + TR(L"» сохранён в launcher_data\\gamepad\\") + name + TR(L".cfg и выбран для этого геймпада."));
        break;
    }
    case ID_PP_RESETALL:
        if (!have) break;
        PadResetToAuto(di);
        PadPageRefreshAll();
        PadPageStatus(TR(L"Все кнопки сброшены: взята раскладка из RetroArch autoconfig (или встроенная)."));
        break;
    case ID_PP_FOLDER: {
        std::wstring dir;
        if (!PickFolder(g_pp.wnd, TR(L"Папка RetroArch (или RetroArch\\autoconfig)"), dir)) break;
        {
            std::lock_guard<std::mutex> lk(g_padMx);
            g_padAutoUser = dir;
        }
        PadSaveSettings();
        PadRefreshAutoRoot();
        PadPageStatus(TR(L"Папка выбрана, раскладки перечитываются…"));
        break;
    }
    case ID_PP_CLOSE:
        PadPageClose();
        break;
    case ID_PP_DEV:
        if (code == CBN_SELCHANGE) {
            int i = (int)SendMessageW(g_pp.cbDev, CB_GETCURSEL, 0, 0);
            if (i >= 0 && i < (int)g_pp.devIds.size()) { g_pp.selDev = g_pp.devIds[i]; PadPageRefreshAll(); }
        }
        break;
    case ID_PP_PRESET:
        if (code == CBN_SELCHANGE && have) {
            int i = (int)SendMessageW(g_pp.cbPreset, CB_GETCURSEL, 0, 0);
            if (i == 0) {
                PadResetToAuto(di);
                PadPageStatus(TR(L"Выбрана раскладка «Авто»."));
            } else if (i > 0 && i <= (int)g_pp.presets.size()) {
                PadProfile p;
                if (PadLoadPreset(g_pp.presets[i - 1], p)) {
                    PadSetActive(di.key, p, p.name);
                    std::wstring msg = TR(L"Выбран пресет «") + p.name + RQ() + std::wstring(L".");
                    if (p.driver != di.kind) msg += TR(L"  Он сделан для другого типа подключения (XInput / DirectInput): кнопки могут не совпасть.");
                    PadPageStatus(msg);
                } else {
                    PadPageStatus(TR(L"Не удалось прочитать пресет."));
                }
            }
            PadPageRefreshAll();
        }
        break;
    }
}

// ---------- отрисовка списка: свои цвета и заголовки групп ----------
static LRESULT PadPageListDraw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        int row = (int)cd->nmcd.dwItemSpec;
        int kind = row >= 0 && row < (int)g_pp.rowKind.size() ? g_pp.rowKind[row] : -2;
        bool sel = ListView_GetItemState(g_pp.list, row, LVIS_SELECTED) != 0;
        cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
        bool learning = kind >= 0 && g_pp.learnAct == kind;
        if (kind == -1) {
            cd->clrText = g_th.sel;
            cd->clrTextBk = RGB((GetRValue(g_th.panel) * 3 + GetRValue(g_th.border)) / 4,
                                (GetGValue(g_th.panel) * 3 + GetGValue(g_th.border)) / 4,
                                (GetBValue(g_th.panel) * 3 + GetBValue(g_th.border)) / 4);
            SelectObject(cd->nmcd.hdc, g_fontBold);
        } else if (sel) {
            cd->clrText = g_th.selText;
            cd->clrTextBk = g_th.sel;
            SelectObject(cd->nmcd.hdc, g_font);
        } else {
            cd->clrText = (kind <= -10) ? g_th.hint : g_th.text;
            cd->clrTextBk = g_th.panel;
            SelectObject(cd->nmcd.hdc, g_font);
        }
        if (learning) { cd->clrText = RGB(255, 214, 64); cd->clrTextBk = RGB(60, 52, 20); }
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT;
        return CDRF_NEWFONT;
    }
    }
    return CDRF_DODEFAULT;
}

static void PadPageTick() {
    DWORD now = GetTickCount();
    if (g_pp.learnAct >= 0 || g_pp.learnLg >= 0) {
        if ((int)(now - g_pp.learnEnd) >= 0) {
            if (g_padLearnOn.exchange(false)) {                // время вышло (если кнопку уже поймали - придёт сообщение)
                if (g_pp.learnLg >= 0 && g_pp.wizard) {
                    ++g_pp.wizStep;                            // шаг мастера пропущен
                    PadPageWizardStep();
                } else {
                    PadPageCancelLearn(TR(L"Время вышло \u2014 кнопка не назначена."));
                }
            }
        } else {
            int secs = (int)((g_pp.learnEnd - now + 999) / 1000);
            if (secs != g_pp.lastSecs) {
                g_pp.lastSecs = secs;
                if (g_pp.learnAct >= 0) PadPageUpdateRow(g_pp.learnAct);
            }
        }
    }
    unsigned m = g_padLiveMask.load();
    if (m != g_pp.lastMask) {                                  // кнопки на рисунке подсвечиваются, пока их держат
        g_pp.lastMask = m;
        InvalidateRect(g_pp.wnd, &g_pp.picRc, FALSE);
    }
}

static void PadPagePaint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(mem, bmp);
    FillRect(mem, &rc, g_brBg);

    PadInfo di;
    PadProfile pr;
    bool have = PadPageCur(di, pr);
    HBRUSH pb = CreateSolidBrush(g_th.panel);
    HPEN pp = CreatePen(PS_SOLID, 1, g_th.border);
    HGDIOBJ obr = SelectObject(mem, pb);
    HGDIOBJ opn = SelectObject(mem, pp);
    RoundRect(mem, g_pp.picRc.left, g_pp.picRc.top, g_pp.picRc.right, g_pp.picRc.bottom, S(12), S(12));
    if (g_pp.legRc.bottom - g_pp.legRc.top > S(80))
        RoundRect(mem, g_pp.legRc.left, g_pp.legRc.top, g_pp.legRc.right, g_pp.legRc.bottom, S(12), S(12));
    SelectObject(mem, obr);
    SelectObject(mem, opn);
    DeleteObject(pb);
    DeleteObject(pp);

    int fam = have ? pr.family : PF_GENERIC;
    unsigned sel = have ? PadSelMask(pr, PadPageSelKind(), g_pp.learnLg) : 0;
    PadDrawPad(mem, g_pp.picRc, fam, have, have ? g_padLiveMask.load() : 0, sel);
    if (!have) {
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, g_th.hint);
        SelectObject(mem, g_font);
        RECT t = g_pp.picRc;
        t.top = t.bottom - g_fontH - S(14);
        DrawTextW(mem, TR(L"Геймпад не подключён"), -1, &t, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    if (g_pp.legRc.bottom - g_pp.legRc.top > S(80)) PadPaintLegend(mem, g_pp.legRc);

    // заголовок страницы
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, g_th.text);
    SelectObject(mem, g_fontTitle);
    RECT tr = { g_pp.legRc.left, S(16), rc.right - S(16), S(16) + g_titleH + S(8) };
    DrawTextW(mem, TR(L"Настройки геймпада"), -1, &tr, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);

    if (g_pp.list) FrameChild(hwnd, g_pp.list, mem);
    if (g_pp.cbDev) FrameChild(hwnd, g_pp.cbDev, mem);         // выпадающие списки тоже получают рамку фокуса
    if (g_pp.cbPreset) FrameChild(hwnd, g_pp.cbPreset, mem);
    BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top, mem,
           ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

static HWND PpBtn(HWND p, const wchar_t* t, int id) { return Mk(p, L"BUTTON", t, BS_OWNERDRAW | WS_TABSTOP, id); }

static void PadPageCreate(HWND hwnd) {
    g_pp.wnd = hwnd;
    auto label = [&](const wchar_t* t) {
        HWND h = Mk(hwnd, L"STATIC", t, SS_LEFT | SS_NOPREFIX, ID_PP_LBL);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
        return h;
    };
    g_pp.info = Mk(hwnd, L"STATIC", L"", SS_LEFT | SS_NOPREFIX, ID_PP_INFO);
    g_pp.lblAct = label(TR(L"Действие"));
    g_pp.lblBtn = label(TR(L"Кнопки геймпада"));
    g_pp.list = Mk(hwnd, WC_LISTVIEWW, L"",
                   LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER | WS_TABSTOP, ID_PP_LIST);
    ListView_SetExtendedListViewStyle(g_pp.list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    LVCOLUMNW col = {};
    col.mask = LVCF_WIDTH;
    col.cx = 300;
    ListView_InsertColumn(g_pp.list, 0, &col);
    col.cx = 200;
    ListView_InsertColumn(g_pp.list, 1, &col);
    ListView_SetBkColor(g_pp.list, g_th.panel);
    ListView_SetTextBkColor(g_pp.list, g_th.panel);
    ListView_SetTextColor(g_pp.list, g_th.text);
    ThemeCtl(g_pp.list, L"DarkMode_Explorer", L"Explorer");
    {
        HIMAGELIST il = ImageList_Create(1, IMax(g_fontH + S(10), S(28)), ILC_COLOR32, 1, 1);   // высота строк
        if (il) ListView_SetImageList(g_pp.list, il, LVSIL_SMALL);
    }
    g_pp.lblDev = label(TR(L"Геймпад"));
    g_pp.cbDev = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_PP_DEV);
    g_pp.lblPreset = label(TR(L"Пресет кнопок (файл .cfg)"));
    g_pp.cbPreset = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_PP_PRESET);
    ThemeCtl(g_pp.cbDev, L"DarkMode_CFD", L"CFD");
    ThemeCtl(g_pp.cbPreset, L"DarkMode_CFD", L"CFD");
    g_pp.bEnable = PpBtn(hwnd, L"", ID_PP_ENABLE);
    g_pp.bRemap = PpBtn(hwnd, TR(L"Переназначить выбранное  (Select)"), ID_PP_REMAP);
    g_pp.bResetOne = PpBtn(hwnd, TR(L"Сбросить выбранное по умолчанию"), ID_PP_RESETONE);
    g_pp.bWizard = PpBtn(hwnd, TR(L"Мастер: назначить все кнопки геймпада…"), ID_PP_WIZARD);
    g_pp.bSave = PpBtn(hwnd, TR(L"Сохранить как пресет…"), ID_PP_SAVE);
    g_pp.bResetAll = PpBtn(hwnd, TR(L"Сбросить всё (взять из RetroArch)"), ID_PP_RESETALL);
    g_pp.bFolder = PpBtn(hwnd, TR(L"Папка RetroArch autoconfig…"), ID_PP_FOLDER);
    g_pp.bClose = PpBtn(hwnd, TR(L"Закрыть  (B)"), ID_PP_CLOSE);
    g_pp.status = Mk(hwnd, L"STATIC", TR(L"Выберите строку и нажмите Select на геймпаде (или кнопку «Переназначить»), затем в течение 5 секунд нажмите новую кнопку."),
                     SS_LEFT | SS_NOPREFIX, ID_HINT);
}

static LRESULT CALLBACK PadPageProc(HWND hwnd, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        PadPageCreate(hwnd);
        return 0;
    case WM_SIZE:
        PadPageLayout();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:                                          // подсветка фокуса только у активного окна
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_PAINT:
        PadPagePaint(hwnd);
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return OnCtlColor(m, (HDC)w, (HWND)l);
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)l;
        if (d->CtlType != ODT_BUTTON) break;
        DrawThemedButton(d, kNoColor, d->CtlID == ID_PP_ENABLE);
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(w), code = HIWORD(w);
        if (id == IDCANCEL) {                                  // Esc на клавиатуре
            if (g_pp.learnAct >= 0 || g_pp.learnLg >= 0) PadPageCancelLearn(TR(L"Назначение отменено."));
            else PadPageClose();
            return 0;
        }
        if (id == IDOK) {
            if (GetFocus() == g_pp.list) PadPageRemapSelected();
            return 0;
        }
        if (code == LBN_SETFOCUS || code == LBN_KILLFOCUS || code == CBN_SETFOCUS || code == CBN_KILLFOCUS) {
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        PadPageOnCommand(id, code);
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR* nh = (NMHDR*)l;
        if (nh->idFrom != ID_PP_LIST) break;
        switch (nh->code) {
        case NM_CUSTOMDRAW:
            return PadPageListDraw((NMLVCUSTOMDRAW*)l);
        case LVN_ITEMCHANGED: {
            NMLISTVIEW* nl = (NMLISTVIEW*)l;
            if ((nl->uChanged & LVIF_STATE) && (nl->uNewState & LVIS_SELECTED) && !(nl->uOldState & LVIS_SELECTED)) {
                if (nl->iItem >= 0 && nl->iItem < (int)g_pp.rowKind.size() && g_pp.rowKind[nl->iItem] == -1)
                    PadPageListMove(1);                        // на заголовок группы встать нельзя
                else
                    InvalidateRect(hwnd, &g_pp.picRc, FALSE);  // на рисунке подсвечиваются кнопки выбранного действия
            }
            return 0;
        }
        case NM_DBLCLK:
            PadPageRemapSelected();
            return 0;
        case NM_SETFOCUS:
        case NM_KILLFOCUS:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    }
    case WM_TIMER:
        if (w == kPpTimer) { PadPageTick(); return 0; }
        break;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY: {
        KillTimer(hwnd, kPpTimer);
        g_padLearnOn = false;
        g_pp.learnAct = g_pp.learnLg = -1;
        g_padPage = nullptr;
        g_pp.wnd = nullptr;
        return 0;
    }
    }
    return DefWindowProcW(hwnd, m, w, l);
}

static void OpenPadOptions(bool startWizard) {
    HWND ex = g_padPage.load();
    if (ex) {
        ForceForeground(ex);
        if (startWizard) PadPageStartWizard();
        return;
    }
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    RECT w = mi.rcWork;                                        // рабочая область: нижняя панель Windows не перекрывается
    int keepDev = g_pp.selDev;
    g_pp = PadPage();
    g_pp.selDev = keepDev;
    HWND h = CreateWindowExW(0, L"GLPadPage", TR(L"Настройки геймпада"), WS_POPUP | WS_CLIPCHILDREN,
                             w.left, w.top, w.right - w.left, w.bottom - w.top, g_hwnd, nullptr, g_hInst, nullptr);
    if (!h) return;
    g_padPage = h;
    PadPageRefreshAll();
    PadPageLayout();
    SetTimer(h, kPpTimer, 100, nullptr);
    ShowWindow(h, SW_SHOW);
    ForceForeground(h);
    PadFocus(g_pp.list);
    if (startWizard) PadPageStartWizard();
}

// ---------- связь с главным окном ----------
static void PadOnDevices(WPARAM w, LPARAM l) {
    if (w == 1) g_padPendingUnknown = (int)l;
    if (g_padPage.load()) {
        PadPageRefreshAll();
        if (g_padPendingUnknown) {
            PadPageStatus(TR(L"Обнаружен неизвестный геймпад: нажмите «Мастер: назначить все кнопки геймпада…»."));
            g_padPendingUnknown = 0;
        }
    }
}

// неизвестный геймпад: предложить назначить кнопки (когда активно главное окно, а не игра)
static void PadOnTimer() {
    if (!g_padPendingUnknown || g_padPage.load()) return;
    HWND fg = GetForegroundWindow();
    if (!fg || !PadIsOurs(fg) || PadCls(fg) != L"GLMain" || !IsWindowEnabled(g_hwnd)) return;
    PadInfo di;
    int id = g_padPendingUnknown;
    g_padPendingUnknown = 0;
    if (!PadGetInfoById(id, di)) return;
    std::wstring msg = TR(L"Подключён геймпад «") + di.name +
                       TR(L"». Для него нет настроек в RetroArch autoconfig, это неизвестный геймпад.\n\n"
                       L"Назначить кнопки сейчас в «Опции геймпада»?");
    if (MessageBoxW(g_hwnd, msg.c_str(), kAppTitle, MB_YESNO | MB_ICONQUESTION) == IDYES) {
        g_pp.selDev = id;
        OpenPadOptions(true);
    }
}
