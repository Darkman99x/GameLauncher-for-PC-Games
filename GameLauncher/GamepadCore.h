// ============================================================================
//  GamepadCore.h - ядро поддержки геймпадов для GameLauncher
//
//  Здесь только чистая логика (без Windows API): «сырые» входы (кнопка / крестовина /
//  ось), логические кнопки в раскладке Xbox, разбор файлов RetroArch autoconfig
//  (dinput / xinput), профили геймпадов в файлах .cfg и привязки действий лаунчера.
//
//  Логические кнопки названы как на геймпаде Xbox:
//     A  - нижняя кнопка   (у PlayStation это крестик, в RetroArch - RetroPad "B")
//     B  - правая кнопка   (круг,      RetroPad "A")
//     X  - левая кнопка    (квадрат,   RetroPad "Y")
//     Y  - верхняя кнопка  (треугольник, RetroPad "X")
//  Поэтому при чтении конфигов RetroArch буквы A/B и X/Y меняются местами.
// ============================================================================
#pragma once

#include <algorithm>
#include <string>
#include <vector>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <utility>

// Хук перевода подписей: лаунчер подставляет свою функцию (TR); без неё текст не меняется.
static const wchar_t* (*g_padTrHook)(const wchar_t*) = nullptr;
static inline const wchar_t* PadT(const wchar_t* s) { return g_padTrHook ? g_padTrHook(s) : s; }

// ----------------------------------------------------------------------------
//  Логические кнопки и «сырые» входы
// ----------------------------------------------------------------------------
enum PadLg {
    LG_A, LG_B, LG_X, LG_Y, LG_LB, LG_RB, LG_LT, LG_RT, LG_LS, LG_RS, LG_SELECT, LG_START,
    LG_UP, LG_DOWN, LG_LEFT, LG_RIGHT, LG_COUNT
};
enum { PAD_STK_L, PAD_STK_R, PAD_STK_U, PAD_STK_D, PAD_STK_COUNT };      // левый стик: влево, вправо, вверх, вниз
enum { PF_GENERIC = 0, PF_XBOX = 1, PF_PS = 2, PF_NINTENDO = 3 };       // семейство геймпада (подписи кнопок)
enum { PR_NONE = 0, PR_BTN = 1, PR_HAT = 2, PR_AXP = 3, PR_AXN = 4 };   // вид «сырого» входа
enum { PAD_DRV_XINPUT = 0, PAD_DRV_DINPUT = 1 };

// один физический вход: кнопка N, крестовина hN (вверх/вправо/вниз/влево), ось +N / -N
struct PadRaw {
    uint8_t type = PR_NONE, idx = 0, dir = 0;
    bool valid() const { return type != PR_NONE; }
    bool operator==(const PadRaw& o) const { return type == o.type && idx == o.idx && dir == o.dir; }
    bool operator!=(const PadRaw& o) const { return !(*this == o); }
};

static inline std::wstring PadTrimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace((wint_t)s[a])) ++a;
    while (b > a && iswspace((wint_t)s[b - 1])) --b;
    return s.substr(a, b - a);
}

static inline std::wstring PadLowerW(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower((wint_t)c);
    return s;
}

static inline std::wstring PadRawToStr(const PadRaw& r) {            // формат RetroArch: "5", "h0up", "+2", "-1", "nul"
    wchar_t b[32];
    switch (r.type) {
    case PR_BTN: swprintf(b, 32, L"%d", (int)r.idx); return b;
    case PR_HAT: {
        static const wchar_t* const d[4] = { L"up", L"right", L"down", L"left" };
        swprintf(b, 32, L"h%d%ls", (int)r.idx, d[r.dir & 3]);
        return b;
    }
    case PR_AXP: swprintf(b, 32, L"+%d", (int)r.idx); return b;
    case PR_AXN: swprintf(b, 32, L"-%d", (int)r.idx); return b;
    }
    return L"nul";
}

static inline PadRaw PadRawFromStr(const std::wstring& in) {
    PadRaw r;
    std::wstring s = PadLowerW(PadTrimW(in));
    s.erase(std::remove(s.begin(), s.end(), L'"'), s.end());
    if (s.empty() || s == L"nul") return r;
    auto allDigits = [](const std::wstring& t) {
        if (t.empty()) return false;
        for (wchar_t c : t) if (c < L'0' || c > L'9') return false;
        return true;
    };
    if (s[0] == L'h') {
        size_t i = 1;
        while (i < s.size() && s[i] >= L'0' && s[i] <= L'9') ++i;
        if (i == 1) return r;
        int h = (int)wcstol(s.substr(1, i - 1).c_str(), nullptr, 10);
        std::wstring d = s.substr(i);
        int dir = d == L"up" ? 0 : d == L"right" ? 1 : d == L"down" ? 2 : d == L"left" ? 3 : -1;
        if (dir < 0 || h < 0 || h > 3) return r;
        r.type = PR_HAT; r.idx = (uint8_t)h; r.dir = (uint8_t)dir;
        return r;
    }
    if (s[0] == L'+' || s[0] == L'-') {
        std::wstring n = s.substr(1);
        if (!allDigits(n)) return r;
        int a = (int)wcstol(n.c_str(), nullptr, 10);
        if (a < 0 || a > 7) return r;
        r.type = s[0] == L'+' ? PR_AXP : PR_AXN; r.idx = (uint8_t)a;
        return r;
    }
    if (allDigits(s)) {
        int b = (int)wcstol(s.c_str(), nullptr, 10);
        if (b < 0 || b > 127) return r;
        r.type = PR_BTN; r.idx = (uint8_t)b;
    }
    return r;
}

static inline int PadRawEncode(const PadRaw& r) { return (int)r.type | ((int)r.idx << 8) | ((int)r.dir << 16); }
static inline PadRaw PadRawDecode(int v) {
    PadRaw r;
    r.type = (uint8_t)(v & 0xFF); r.idx = (uint8_t)((v >> 8) & 0xFF); r.dir = (uint8_t)((v >> 16) & 0xFF);
    return r;
}

// ----------------------------------------------------------------------------
//  Состояние «сырых» входов устройства и проверка привязки
// ----------------------------------------------------------------------------
static const int kPadAxisThr = 12000;                       // порог оси (из 32767)

struct PadRawState {
    bool btn[128] = {};
    bool hat[4][4] = {};
    int axis[8] = {};
    int rest[8] = {};                                       // положение осей в покое (запоминается при подключении)
};

static inline bool PadRawDown(const PadRawState& s, const PadRaw& r) {
    switch (r.type) {
    case PR_BTN: return r.idx < 128 && s.btn[r.idx];
    case PR_HAT: return r.idx < 4 && r.dir < 4 && s.hat[r.idx][r.dir];
    case PR_AXP: return r.idx < 8 && s.axis[r.idx] > kPadAxisThr && s.rest[r.idx] < kPadAxisThr;
    case PR_AXN: return r.idx < 8 && s.axis[r.idx] < -kPadAxisThr && s.rest[r.idx] > -kPadAxisThr;
    }
    return false;
}

// первый вход, который нажат сейчас, но не был нажат в базовом состоянии (для переназначения кнопок)
static inline bool PadScanNewPress(const PadRawState& cur, const PadRawState& base, PadRaw& out) {
    for (int i = 0; i < 128; ++i)
        if (cur.btn[i] && !base.btn[i]) { out = PadRaw(); out.type = PR_BTN; out.idx = (uint8_t)i; return true; }
    for (int h = 0; h < 4; ++h)
        for (int d = 0; d < 4; ++d)
            if (cur.hat[h][d] && !base.hat[h][d]) {
                out = PadRaw(); out.type = PR_HAT; out.idx = (uint8_t)h; out.dir = (uint8_t)d; return true;
            }
    for (int a = 0; a < 8; ++a) {
        PadRaw p; p.type = PR_AXP; p.idx = (uint8_t)a;
        PadRaw n; n.type = PR_AXN; n.idx = (uint8_t)a;
        if (PadRawDown(cur, p) && !PadRawDown(base, p)) { out = p; return true; }
        if (PadRawDown(cur, n) && !PadRawDown(base, n)) { out = n; return true; }
    }
    return false;
}

// ----------------------------------------------------------------------------
//  Раскладка устройства (логическая кнопка -> «сырой» вход) и действия лаунчера
// ----------------------------------------------------------------------------
struct PadLayout {
    PadRaw lg[LG_COUNT];
    PadRaw stick[PAD_STK_COUNT];
};

static const wchar_t* const kLgKey[LG_COUNT] = {
    L"a", L"b", L"x", L"y", L"lb", L"rb", L"lt", L"rt", L"ls", L"rs", L"select", L"start",
    L"up", L"down", L"left", L"right" };
static const wchar_t* const kStickKey[PAD_STK_COUNT] = { L"left", L"right", L"up", L"down" };

enum PadAct {
    PA_UP, PA_DOWN, PA_LEFT, PA_RIGHT, PA_CONFIRM, PA_BACK, PA_PREV, PA_NEXT, PA_MOD, PA_PGUP, PA_PGDN,
    PA_ACTX, PA_ACTY,
    PA_QUICK, PA_LAUNCH,
    PA_QUICKVIEW,
    PA_GAME_EDITOR, PA_GAME_SHOT, PA_GAME_SHADER,
    PA_COUNT
};

// d1 / d2: что назначается по умолчанию: -1 ничего, 0..15 логическая кнопка, 100..103 левый стик (PAD_STK_*)
struct PadActDef { const wchar_t* key; const wchar_t* name; int group; int d1, d2; bool hold; };

static const wchar_t* const kPadGroups[] = {
    L"Навигация и общие действия", L"Лаунчер", L"Редактор шейдеров", L"Во время игры (удерживать)" };

static const PadActDef kPadActs[PA_COUNT] = {
    { L"up",       L"Вверх (списки, таблицы, кнопки)",                      0, LG_UP,     100 + PAD_STK_U, false },
    { L"down",     L"Вниз",                                                 0, LG_DOWN,   100 + PAD_STK_D, false },
    { L"left",     L"Влево",                                                0, LG_LEFT,   100 + PAD_STK_L, false },
    { L"right",    L"Вправо",                                               0, LG_RIGHT,  100 + PAD_STK_R, false },
    { L"confirm",  L"Выбрать: нажать кнопку, запустить игру, открыть список", 0, LG_A,    -1, false },
    { L"back",     L"Назад: закрыть окно, отмена",                          0, LG_B,      -1, false },
    { L"prev",     L"Предыдущий список / группа кнопок",                    0, LG_LB,     -1, false },
    { L"next",     L"Следующий список / группа кнопок",                     0, LG_RB,     -1, false },
    { L"mod",      L"Зажать, чтобы двигать и менять значения (с крестовиной)", 0, LG_A,   -1, false },
    { L"pgup",     L"Страница вверх в списке",                              0, LG_LT,     -1, false },
    { L"pgdn",     L"Страница вниз в списке",                               0, LG_RT,     -1, false },
    { L"actx",     L"Дополнительно 1: изменить, переименовать, редактировать", 0, LG_X,   -1, false },
    { L"acty",     L"Дополнительно 2: добавить игру, категорию, скриншот",  0, LG_Y,      -1, false },
    { L"quick",    L"Быстрый вызов опций лаунчера",                         1, LG_SELECT, -1, false },
    { L"launch",   L"Запустить выбранную игру",                             1, LG_START,  -1, false },
    { L"quickview",L"Быстрый вызов вкладки «Вид» в редакторе шейдеров",     2, LG_SELECT, -1, false },
    { L"gameeditor", L"Открыть редактор шейдеров в игре",                   3, LG_START,  -1, true },
    { L"gameshot", L"Сделать скриншот в игре",                              3, -1,        -1, true },
    { L"gameshader", L"Включить / выключить шейдер в игре",                 3, -1,        -1, true },
};

// строки-пояснения, которые зависят от кнопки-модификатора (PA_MOD); сами по себе не назначаются
struct PadDerivedDef { const wchar_t* name; int group; const wchar_t* dirs; };
static const PadDerivedDef kPadDerived[] = {
    { L"Переместить категорию выше / ниже (колонка «Категории»)",         1, L"\u2191 / \u2193" },
    { L"Поднять / опустить шейдер в цепочке (вкладка «Цепочка»)",         2, L"\u2191 / \u2193" },
    { L"Изменить значение параметра на один шаг (вкладка «Параметры»)",   2, L"\u2190 / \u2192" },
};
static const int kPadDerivedCount = (int)(sizeof(kPadDerived) / sizeof(kPadDerived[0]));

// ----------------------------------------------------------------------------
//  Профиль геймпада
// ----------------------------------------------------------------------------
struct PadProfile {
    std::wstring name;                  // имя пресета (и имя файла .cfg)
    int driver = PAD_DRV_DINPUT;
    std::wstring devName;
    int vid = 0, pid = 0;
    int family = PF_GENERIC;
    PadLayout layout;
    std::vector<PadRaw> bind[PA_COUNT];
    std::wstring source;                // откуда взята раскладка (файл RetroArch / встроенная / вручную)
    bool known = false;                 // раскладка известна (найден конфиг, встроенная или назначена вручную)
};

static inline void PadDefaultBindings(PadProfile& p) {
    for (int a = 0; a < PA_COUNT; ++a) {
        p.bind[a].clear();
        int ds[2] = { kPadActs[a].d1, kPadActs[a].d2 };
        for (int d : ds) {
            PadRaw r;
            if (d >= 100 && d < 100 + PAD_STK_COUNT) r = p.layout.stick[d - 100];
            else if (d >= 0 && d < LG_COUNT) r = p.layout.lg[d];
            if (!r.valid()) continue;
            bool dup = false;
            for (const auto& x : p.bind[a]) if (x == r) dup = true;
            if (!dup) p.bind[a].push_back(r);
        }
    }
}

// какая логическая кнопка стоит на этом входе: 0..15, 100.. = стик, -1 = никакая
static inline int PadLgOfRaw(const PadLayout& L, const PadRaw& r) {
    if (!r.valid()) return -1;
    for (int g = 0; g < LG_COUNT; ++g) if (L.lg[g] == r) return g;
    for (int s = 0; s < PAD_STK_COUNT; ++s) if (L.stick[s] == r) return 100 + s;
    return -1;
}

static inline std::wstring PadLgName(int lg, int fam) {
    static const wchar_t* const xb[12] = { L"A", L"B", L"X", L"Y", L"LB", L"RB", L"LT", L"RT", L"LS (L3)", L"RS (R3)", L"Select", L"Start" };
    static const wchar_t* const ps[12] = { L"\u2715", L"\u25CB", L"\u25A1", L"\u25B3", L"L1", L"R1", L"L2", L"R2", L"L3", L"R3", L"Select", L"Start" };
    static const wchar_t* const nt[12] = { L"B", L"A", L"Y", L"X", L"L", L"R", L"ZL", L"ZR", L"L3", L"R3", L"Select", L"Start" };
    static const wchar_t* const dp[4] = { L"D-Pad \u2191", L"D-Pad \u2193", L"D-Pad \u2190", L"D-Pad \u2192" };
    static const wchar_t* const st[4] = { L"Л. стик \u2190", L"Л. стик \u2192", L"Л. стик \u2191", L"Л. стик \u2193" };
    if (lg >= 100 && lg < 100 + PAD_STK_COUNT) return PadT(st[lg - 100]);
    if (lg >= LG_UP && lg <= LG_RIGHT) return dp[lg - LG_UP];
    if (lg < 0 || lg >= 12) return L"?";
    return fam == PF_PS ? ps[lg] : fam == PF_NINTENDO ? nt[lg] : xb[lg];
}

static inline std::wstring PadRawGenericName(const PadRaw& r) {
    wchar_t b[48];
    static const wchar_t* const ar[4] = { L"\u2191", L"\u2192", L"\u2193", L"\u2190" };
    switch (r.type) {
    case PR_BTN: swprintf(b, 48, PadT(L"Кнопка %d"), (int)r.idx + 1); return b;
    case PR_HAT: swprintf(b, 48, PadT(L"Крестовина %d %ls"), (int)r.idx + 1, ar[r.dir & 3]); return b;
    case PR_AXP: swprintf(b, 48, PadT(L"Ось %d +"), (int)r.idx + 1); return b;
    case PR_AXN: swprintf(b, 48, PadT(L"Ось %d \u2212"), (int)r.idx + 1); return b;
    }
    return PadT(L"не назначено");
}

// подпись для списка привязок действия: «A», «D-Pad ↑ / Л. стик ↑», «Кнопка 5»
static inline std::wstring PadBindText(const PadProfile& p, const std::vector<PadRaw>& v) {
    if (v.empty()) return PadT(L"не назначено");
    std::wstring s;
    for (const auto& r : v) {
        if (!s.empty()) s += L" / ";
        int g = PadLgOfRaw(p.layout, r);
        s += g >= 0 ? PadLgName(g, p.family) : PadRawGenericName(r);
    }
    return s;
}

// ----------------------------------------------------------------------------
//  Простой разбор «ключ = "значение"» (формат файлов RetroArch и наших .cfg)
// ----------------------------------------------------------------------------
typedef std::vector<std::pair<std::wstring, std::wstring>> PadKV;

static inline void PadParseKV(const std::wstring& text, PadKV& out) {
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find(L'\n', pos);
        if (e == std::wstring::npos) e = text.size();
        std::wstring line = PadTrimW(text.substr(pos, e - pos));
        pos = e + 1;
        if (!line.empty() && line[0] == 0xFEFF) line = PadTrimW(line.substr(1));
        if (line.empty() || line[0] == L'#' || line[0] == L';') continue;
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring k = PadLowerW(PadTrimW(line.substr(0, eq)));
        std::wstring v = PadTrimW(line.substr(eq + 1));
        if (v.size() >= 2 && v.front() == L'"' && v.back() == L'"') v = v.substr(1, v.size() - 2);
        else if (!v.empty() && v.front() == L'"') v = v.substr(1);
        out.push_back(std::make_pair(k, v));
    }
}

static inline int PadToInt(const std::wstring& s) { return (int)wcstol(PadTrimW(s).c_str(), nullptr, 10); }

// ----------------------------------------------------------------------------
//  Файлы RetroArch autoconfig
// ----------------------------------------------------------------------------
struct PadCfgInfo { std::wstring dev, display; int vid = 0, pid = 0; };

struct PadRetroKey { const wchar_t* key; int lg; };       // lg: 0..15 логическая кнопка, 100.. стик
static const PadRetroKey kPadRetroKeys[] = {
    { L"input_b_btn", LG_A },  { L"input_a_btn", LG_B },  { L"input_y_btn", LG_X },  { L"input_x_btn", LG_Y },
    { L"input_l_btn", LG_LB }, { L"input_r_btn", LG_RB },
    { L"input_l2_btn", LG_LT }, { L"input_l2_axis", LG_LT }, { L"input_r2_btn", LG_RT }, { L"input_r2_axis", LG_RT },
    { L"input_l3_btn", LG_LS }, { L"input_r3_btn", LG_RS },
    { L"input_select_btn", LG_SELECT }, { L"input_start_btn", LG_START },
    { L"input_up_btn", LG_UP }, { L"input_down_btn", LG_DOWN }, { L"input_left_btn", LG_LEFT }, { L"input_right_btn", LG_RIGHT },
    { L"input_l_x_minus_axis", 100 + PAD_STK_L }, { L"input_l_x_plus_axis", 100 + PAD_STK_R },
    { L"input_l_y_minus_axis", 100 + PAD_STK_U }, { L"input_l_y_plus_axis", 100 + PAD_STK_D },
};

// lay может быть nullptr (нужны только имя и идентификаторы)
static inline void PadParseRetro(const std::wstring& text, PadCfgInfo& info, PadLayout* lay) {
    PadKV kv;
    PadParseKV(text, kv);
    for (const auto& e : kv) {
        if (e.first == L"input_device") info.dev = e.second;
        else if (e.first == L"input_device_display_name") info.display = e.second;
        else if (e.first == L"input_vendor_id") info.vid = PadToInt(e.second);
        else if (e.first == L"input_product_id") info.pid = PadToInt(e.second);
        if (!lay) continue;
        for (const auto& rk : kPadRetroKeys) {
            if (e.first != rk.key) continue;
            PadRaw r = PadRawFromStr(e.second);
            if (!r.valid()) break;
            PadRaw& dst = rk.lg >= 100 ? lay->stick[rk.lg - 100] : lay->lg[rk.lg];
            if (!dst.valid()) dst = r;                       // _btn имеет приоритет над _axis (идут раньше в файле)
            break;
        }
    }
}

// ----------------------------------------------------------------------------
//  Встроенные раскладки (если в RetroArch autoconfig конфига нет)
// ----------------------------------------------------------------------------
static inline PadRaw PadMk(int type, int idx, int dir = 0) {
    PadRaw r; r.type = (uint8_t)type; r.idx = (uint8_t)idx; r.dir = (uint8_t)dir; return r;
}

static inline void PadSetDpadHat0(PadLayout& L) {
    L.lg[LG_UP] = PadMk(PR_HAT, 0, 0);
    L.lg[LG_RIGHT] = PadMk(PR_HAT, 0, 1);
    L.lg[LG_DOWN] = PadMk(PR_HAT, 0, 2);
    L.lg[LG_LEFT] = PadMk(PR_HAT, 0, 3);
}

static inline void PadSetStick01(PadLayout& L) {
    L.stick[PAD_STK_L] = PadMk(PR_AXN, 0);
    L.stick[PAD_STK_R] = PadMk(PR_AXP, 0);
    L.stick[PAD_STK_U] = PadMk(PR_AXN, 1);
    L.stick[PAD_STK_D] = PadMk(PR_AXP, 1);
}

// XInput: Xbox 360 / One. Номера кнопок и осей - как в драйвере xinput RetroArch.
static inline PadLayout PadLayoutXInput() {
    PadLayout L;
    L.lg[LG_A] = PadMk(PR_BTN, 0);  L.lg[LG_B] = PadMk(PR_BTN, 1);
    L.lg[LG_X] = PadMk(PR_BTN, 2);  L.lg[LG_Y] = PadMk(PR_BTN, 3);
    L.lg[LG_LB] = PadMk(PR_BTN, 4); L.lg[LG_RB] = PadMk(PR_BTN, 5);
    L.lg[LG_START] = PadMk(PR_BTN, 6); L.lg[LG_SELECT] = PadMk(PR_BTN, 7);
    L.lg[LG_LS] = PadMk(PR_BTN, 8); L.lg[LG_RS] = PadMk(PR_BTN, 9);
    L.lg[LG_LT] = PadMk(PR_AXP, 4); L.lg[LG_RT] = PadMk(PR_AXP, 5);
    PadSetDpadHat0(L);
    PadSetStick01(L);
    return L;
}

// DirectInput: неизвестный геймпад (предположение, чтобы им можно было пользоваться до настройки)
static inline PadLayout PadLayoutDInputGeneric() {
    PadLayout L;
    L.lg[LG_A] = PadMk(PR_BTN, 0);  L.lg[LG_B] = PadMk(PR_BTN, 1);
    L.lg[LG_X] = PadMk(PR_BTN, 2);  L.lg[LG_Y] = PadMk(PR_BTN, 3);
    L.lg[LG_LB] = PadMk(PR_BTN, 4); L.lg[LG_RB] = PadMk(PR_BTN, 5);
    L.lg[LG_SELECT] = PadMk(PR_BTN, 6); L.lg[LG_START] = PadMk(PR_BTN, 7);
    L.lg[LG_LS] = PadMk(PR_BTN, 8); L.lg[LG_RS] = PadMk(PR_BTN, 9);
    PadSetDpadHat0(L);
    PadSetStick01(L);
    return L;
}

// DualShock 4 / DualSense в режиме DirectInput
static inline PadLayout PadLayoutDS4() {
    PadLayout L;
    L.lg[LG_X] = PadMk(PR_BTN, 0);  L.lg[LG_A] = PadMk(PR_BTN, 1);        // квадрат, крестик
    L.lg[LG_B] = PadMk(PR_BTN, 2);  L.lg[LG_Y] = PadMk(PR_BTN, 3);        // круг, треугольник
    L.lg[LG_LB] = PadMk(PR_BTN, 4); L.lg[LG_RB] = PadMk(PR_BTN, 5);
    L.lg[LG_LT] = PadMk(PR_BTN, 6); L.lg[LG_RT] = PadMk(PR_BTN, 7);
    L.lg[LG_SELECT] = PadMk(PR_BTN, 8); L.lg[LG_START] = PadMk(PR_BTN, 9);
    L.lg[LG_LS] = PadMk(PR_BTN, 10); L.lg[LG_RS] = PadMk(PR_BTN, 11);
    PadSetDpadHat0(L);
    PadSetStick01(L);
    return L;
}

// раскладка XInput из конфига RetroArch проверяется: четыре кнопки A/B/X/Y должны быть разными кнопками 0..3,
// Start/Select - кнопками 6/7. Иначе (другая нумерация в файле) берётся встроенная раскладка.
static inline bool PadValidateXInputLayout(const PadLayout& L) {
    bool seen[4] = { false, false, false, false };
    for (int g = LG_A; g <= LG_Y; ++g) {
        const PadRaw& r = L.lg[g];
        if (r.type != PR_BTN || r.idx > 3 || seen[r.idx]) return false;
        seen[r.idx] = true;
    }
    const PadRaw& s = L.lg[LG_START];
    const PadRaw& b = L.lg[LG_SELECT];
    if (s.type != PR_BTN || b.type != PR_BTN) return false;
    if (!((s.idx == 6 && b.idx == 7) || (s.idx == 7 && b.idx == 6))) return false;
    return true;
}

static inline bool PadContainsI(const std::wstring& lowerHay, const wchar_t* needle) {
    return lowerHay.find(needle) != std::wstring::npos;
}

static inline int PadFamilyOf(bool xinput, int vid, int pid, const std::wstring& name) {
    (void)pid;
    if (xinput) return PF_XBOX;
    if (vid == 0x054C) return PF_PS;
    if (vid == 0x057E) return PF_NINTENDO;
    if (vid == 0x045E) return PF_XBOX;
    std::wstring n = PadLowerW(name);
    if (PadContainsI(n, L"playstation") || PadContainsI(n, L"dualshock") || PadContainsI(n, L"dualsense") ||
        PadContainsI(n, L"wireless controller") || PadContainsI(n, L"ps4") || PadContainsI(n, L"ps5"))
        return PF_PS;
    if (PadContainsI(n, L"xbox") || PadContainsI(n, L"xinput")) return PF_XBOX;
    if (PadContainsI(n, L"nintendo") || PadContainsI(n, L"switch") || PadContainsI(n, L"joy-con") ||
        PadContainsI(n, L"pro controller"))
        return PF_NINTENDO;
    return PF_GENERIC;
}

// ----------------------------------------------------------------------------
//  Профиль <-> текст .cfg
// ----------------------------------------------------------------------------
static inline std::wstring PadCleanVal(std::wstring s) {
    s.erase(std::remove(s.begin(), s.end(), L'"'), s.end());
    s.erase(std::remove(s.begin(), s.end(), L'\r'), s.end());
    s.erase(std::remove(s.begin(), s.end(), L'\n'), s.end());
    return s;
}

static inline std::wstring PadBindToStr(const std::vector<PadRaw>& v) {
    if (v.empty()) return L"nul";
    std::wstring s;
    for (const auto& r : v) {
        if (!s.empty()) s += L"|";
        s += PadRawToStr(r);
    }
    return s;
}

static inline std::vector<PadRaw> PadBindFromStr(const std::wstring& s) {
    std::vector<PadRaw> v;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t e = s.find(L'|', pos);
        if (e == std::wstring::npos) e = s.size();
        PadRaw r = PadRawFromStr(s.substr(pos, e - pos));
        if (r.valid() && v.size() < 4) v.push_back(r);
        pos = e + 1;
    }
    return v;
}

static inline std::wstring PadProfileToText(const PadProfile& p) {
    std::wstring o = L"# Game Launcher: пресет геймпада (кнопки в формате RetroArch: N - кнопка, hNup/right/down/left - крестовина, +N/-N - ось)\r\n";
    auto put = [&](const std::wstring& k, const std::wstring& v) { o += k + L" = \"" + PadCleanVal(v) + L"\"\r\n"; };
    put(L"profile_name", p.name);
    put(L"driver", p.driver == PAD_DRV_XINPUT ? L"xinput" : L"dinput");
    put(L"device_name", p.devName);
    put(L"vendor_id", std::to_wstring(p.vid));
    put(L"product_id", std::to_wstring(p.pid));
    put(L"family", p.family == PF_XBOX ? L"xbox" : p.family == PF_PS ? L"ps" : p.family == PF_NINTENDO ? L"nintendo" : L"generic");
    put(L"source", p.source);
    put(L"known", p.known ? L"1" : L"0");
    for (int g = 0; g < LG_COUNT; ++g) put(std::wstring(L"layout_") + kLgKey[g], PadRawToStr(p.layout.lg[g]));
    for (int s = 0; s < PAD_STK_COUNT; ++s) put(std::wstring(L"layout_stick_") + kStickKey[s], PadRawToStr(p.layout.stick[s]));
    for (int a = 0; a < PA_COUNT; ++a) put(std::wstring(L"bind_") + kPadActs[a].key, PadBindToStr(p.bind[a]));
    return o;
}

static inline bool PadProfileFromText(const std::wstring& text, PadProfile& p) {
    PadKV kv;
    PadParseKV(text, kv);
    if (kv.empty()) return false;
    bool hasBind[PA_COUNT] = {};
    bool any = false;
    p = PadProfile();
    for (const auto& e : kv) {
        const std::wstring& k = e.first;
        const std::wstring& v = e.second;
        if (k == L"profile_name") { p.name = v; any = true; }
        else if (k == L"driver") p.driver = PadLowerW(v) == L"xinput" ? PAD_DRV_XINPUT : PAD_DRV_DINPUT;
        else if (k == L"device_name") p.devName = v;
        else if (k == L"vendor_id") p.vid = PadToInt(v);
        else if (k == L"product_id") p.pid = PadToInt(v);
        else if (k == L"family") {
            std::wstring f = PadLowerW(v);
            p.family = f == L"xbox" ? PF_XBOX : f == L"ps" ? PF_PS : f == L"nintendo" ? PF_NINTENDO : PF_GENERIC;
        }
        else if (k == L"source") p.source = v;
        else if (k == L"known") p.known = (v == L"1");
        else if (k.compare(0, 13, L"layout_stick_") == 0) {
            for (int s = 0; s < PAD_STK_COUNT; ++s)
                if (k.substr(13) == kStickKey[s]) { p.layout.stick[s] = PadRawFromStr(v); any = true; }
        }
        else if (k.compare(0, 7, L"layout_") == 0) {
            for (int g = 0; g < LG_COUNT; ++g)
                if (k.substr(7) == kLgKey[g]) { p.layout.lg[g] = PadRawFromStr(v); any = true; }
        }
        else if (k.compare(0, 5, L"bind_") == 0) {
            for (int a = 0; a < PA_COUNT; ++a)
                if (k.substr(5) == kPadActs[a].key) { p.bind[a] = PadBindFromStr(v); hasBind[a] = true; any = true; }
        }
    }
    if (!any) return false;
    PadProfile def = p;
    PadDefaultBindings(def);                                 // отсутствующие в файле действия получают значения по умолчанию
    for (int a = 0; a < PA_COUNT; ++a) if (!hasBind[a]) p.bind[a] = def.bind[a];
    return true;
}

// имя файла без запрещённых символов
static inline std::wstring PadSafeFileName(const std::wstring& in) {
    std::wstring o;
    for (wchar_t c : in) {
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) continue;
        o += c;
    }
    o = PadTrimW(o);
    while (!o.empty() && (o.back() == L'.' || o.back() == L' ')) o.pop_back();
    if (o.size() > 80) o.resize(80);
    return o;
}
