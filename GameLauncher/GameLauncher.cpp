// ============================================================================
//  GameLauncher.cpp  -  меню для запуска игр (Win32 API + GDI+)
//
//  Три колонки:  [Категории] | [Игры выбранной категории] | [Описание и скриншоты]
//
//  Visual Studio 2022:
//    1. Файл -> Создать -> Проект -> "Классическое приложение Windows" (C++)
//       (или "Пустой проект" + Свойства -> Компоновщик -> Система -> Подсистема = Windows)
//    2. Удалите автосгенерированный .cpp и добавьте этот файл (GameLauncher.cpp).
//    3. Конфигурация Release, x64 -> Сборка -> Собрать решение (Ctrl+Shift+B).
//
//  Внешних библиотек не нужно. Файл сохранён в UTF-8 с BOM; если вместо русских
//  букв в окне "кракозябры": Свойства -> C/C++ -> Командная строка -> добавить /utf-8
//
//  Данные (список игр, категории, копии скриншотов) хранятся в папке
//  launcher_data рядом с .exe (library.dat - игры, settings.dat - настройки).
//  Журнал работы: launcher_data\launcher.log (UTF-8; при размере > 2 МБ старый
//  журнал переименовывается в launcher.old.log). В него пишутся запуск, открытие и
//  закрытие редактора шейдеров, запуск и остановка оверлея, ошибки и сбои.
//
//  Кнопка «Настройки»: тёмная/светлая тема, свои цвета текста и выделения,
//  закрепление колонок, пресет шейдера по умолчанию. Положение окна и ширины
//  колонок запоминаются между запусками.
//
//  ШЕЙДЕРЫ RETROARCH (без RetroArch и его ядер) - как подключить:
//    1. С https://github.com/SnowflakePowered/librashader/releases скачайте librashader.dll
//       (x64), а из папки include репозитория - librashader.h и librashader_ld.h.
//    2. Положите librashader.h и librashader_ld.h рядом с GameLauncher.cpp (добавлять в проект
//       не нужно), а librashader.dll - рядом с GameLauncher.exe или в launcher_data.
//    3. Соберите проект под x64. Пресеты .slangp берутся из RetroArch (папка shaders_slang)
//       или из репозитория libretro/slang-shaders.
//    4. В свойствах игры включите «Применять шейдер RetroArch» и выберите пресет.
//       Для любого окна шейдер включается и выключается клавишами Ctrl+Alt+S.
//
//  ГЕЙМПАД (v14): управление лаунчером, настройками и редактором шейдеров геймпадом
//  (XInput и DirectInput). Раскладки берутся из RetroArch\\autoconfig\\dinput и \\xinput
//  (самого RetroArch не нужно), пресеты кнопок хранятся в launcher_data\\gamepad\\*.cfg.
//  Рядом с GameLauncher.cpp должны лежать GamepadCore.h и GamepadSupport.inl.
//  Настройки: Настройки -> «Опции геймпада…». Во время игры: удерживать Start 2 с = редактор шейдеров.
//
//  ЯЗЫК ИНТЕРФЕЙСА: Настройки -> «Язык» (Русский / English), применяется по «ОК». Таблица переводов лежит в
//  Lang_en.inl (рядом с GameLauncher.cpp): ключ - русская строка из кода, значение - английский текст.
//  Новую надпись в коде оборачивайте в TR(L"...") и добавляйте пару в Lang_en.inl.
//
//  ХУК ВНУТРИ ИГРЫ (v12; в v13 Direct3D 9 внутри игры отключён, для него работает оверлей): для игр на Direct3D 11 шейдер применяется
//  прямо в процессе игры (как у ReShade),
//  поэтому работает и в «настоящем» эксклюзивном полноэкранном режиме. Нужны GameHook64.dll (и GameHook32.dll
//  для 32-битных игр) рядом с GameLauncher.exe или в launcher_data; сборка - см. README-хук.md.
//  Для остальных игр автоматически включается прежний способ (окно поверх игры).
// ============================================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <algorithm>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include <cstdio>
#include <cwctype>
#include <cmath>
#include <cstdint>
#include <type_traits>
#include <atomic>
#include <map>
#include <unordered_map>
#include <set>
#include <mutex>
#include <thread>
#include <cstdarg>

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <gdiplus.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <shobjidl.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <wincodec.h>
#include <d3dcompiler.h>
#include <psapi.h>
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>             // геймпады DirectInput
#include <xinput.h>              // геймпады XInput (xinput1_4.dll подгружается динамически)

#include "HookShared.h"       // общий блок памяти с GameHook64.dll / GameHook32.dll
#include "GamepadCore.h"       // ядро поддержки геймпадов (разбор RetroArch autoconfig, профили)

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

// Шейдеры RetroArch: если рядом лежат librashader.h и librashader_ld.h, поддержка включается сама.
#if defined(__has_include)
#if __has_include("librashader_ld.h")
#define HAVE_LIBRASHADER 1
#endif
#endif
#ifndef HAVE_LIBRASHADER
#define HAVE_LIBRASHADER 0
#endif
#if HAVE_LIBRASHADER
#define LIBRA_RUNTIME_D3D11
#include "librashader_ld.h"
#endif

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

using Microsoft::WRL::ComPtr;
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

// ----------------------------------------------------------------------------
//  Константы
// ----------------------------------------------------------------------------
static const wchar_t kAppTitle[]   = L"Game Launcher";
static const wchar_t kAllTitle[]   = L"Все игры";
static const wchar_t kUncatTitle[] = L"Без категории";
static const std::wstring kAll     = L"<<ALL>>";      // виртуальные категории
static const std::wstring kUncat   = L"<<UNCAT>>";

// ----------------------------------------------------------------------------
//  Язык интерфейса: русский / English. Русский текст в коде - это ключ: TR("...") возвращает
//  английский вариант из таблицы Lang_en.inl, если выбран English (иначе тот же русский текст).
// ----------------------------------------------------------------------------
static std::atomic<int> g_lang{ 0 };                       // 0 = русский, 1 = English
#include "Lang_en.inl"

static const std::unordered_map<std::wstring, const wchar_t*>& LangToEn() {
    static const std::unordered_map<std::wstring, const wchar_t*> m = [] {
        std::unordered_map<std::wstring, const wchar_t*> r;
        for (const auto& p : kLangEn) r[p.ru] = p.en;
        return r;
    }();
    return m;
}

// английский или русский текст -> русский ключ (для смены языка у уже созданных окон)
static const std::unordered_map<std::wstring, const wchar_t*>& LangToRu() {
    static const std::unordered_map<std::wstring, const wchar_t*> m = [] {
        std::unordered_map<std::wstring, const wchar_t*> r;
        for (const auto& p : kLangEn) { r[p.ru] = p.ru; r[p.en] = p.ru; }
        return r;
    }();
    return m;
}

static const wchar_t* TR(const wchar_t* ru) {
    if (g_lang.load() == 0 || !ru || !*ru) return ru;
    const auto& m = LangToEn();
    auto it = m.find(ru);
    return it != m.end() ? it->second : ru;
}

static const wchar_t* LQ() { return g_lang.load() == 1 ? L"\u201C" : L"\u00AB"; }   // открывающая кавычка: “ или «
static const wchar_t* RQ() { return g_lang.load() == 1 ? L"\u201D" : L"\u00BB"; }   // закрывающая кавычка: ” или »

static const bool g_padTrInit = (g_padTrHook = TR, true);  // GamepadCore.h переводит подписи через этот же TR

// фильтры диалогов открытия файла: строка с нулями, названия переводятся
static const wchar_t* MakeFilter(int slot, const wchar_t* name, const wchar_t* pattern, bool withAll = true) {
    static std::wstring buf[8];
    std::wstring& b = buf[slot];
    b.assign(TR(name));
    b.push_back(L'\0');
    b.append(pattern);
    b.push_back(L'\0');
    if (withAll) {
        b.append(TR(L"Все файлы"));
        b.push_back(L'\0');
        b.append(L"*.*");
        b.push_back(L'\0');
    }
    return b.c_str();                                      // c_str() даёт ещё один завершающий ноль
}
#define kFilterGames   MakeFilter(0, L"Ярлыки и программы", L"*.lnk;*.exe;*.bat;*.cmd;*.url")
#define kFilterImages  MakeFilter(1, L"Изображения", L"*.png;*.jpg;*.jpeg;*.webp;*.bmp;*.gif;*.tif;*.tiff")
#define kFilterExe     MakeFilter(2, L"Программы", L"*.exe")
#define kFilterCores   MakeFilter(3, L"Ядра libretro (*.dll)", L"*.dll")
#define kFilterShaders MakeFilter(4, L"Пресеты шейдеров RetroArch (slang)", L"*.slangp")

enum {
    ID_CATLIST = 100, ID_CAT_ADD, ID_CAT_RENAME, ID_CAT_DELETE,
    ID_GAMELIST, ID_GAME_ADD, ID_GAME_EDIT, ID_GAME_DELETE,
    ID_LAUNCH, ID_DESC, ID_PREVIEW, ID_THUMBS,
    ID_SHOT_ADD, ID_SHOT_PASTE, ID_SHOT_DELETE,
    ID_HINT, ID_HDR, ID_SETTINGS
};
enum {
    ID_MENU_LAUNCH = 200, ID_MENU_EDIT, ID_MENU_DELETE, ID_MENU_ADDGAME,
    ID_MENU_MOVE_BASE = 300
};
enum {
    ID_D_EDIT1 = 500, ID_D_EDIT2, ID_D_EDIT3, ID_D_COMBO, ID_D_BROWSE,
    ID_D_SHADER, ID_D_EDIT4, ID_D_EDIT5, ID_D_BROWSE2, ID_D_BROWSE3,
    ID_S_DARK, ID_S_LIGHT, ID_S_TEXTCOL, ID_S_SELCOL, ID_S_RESET, ID_S_LOCK, ID_S_SCALE, ID_S_BORDERCOL, ID_S_FONT, ID_S_FONTSIZE,
    ID_S_DEFSH, ID_S_DEFSHBR, ID_S_SHDIR, ID_S_SHBROWSE, ID_S_SHOTS,
    ID_C_ENABLE, ID_C_KEY, ID_C_SHADER, ID_C_PNG, ID_C_JPG, ID_C_WEBP, ID_C_RES, ID_S_SRC, ID_D_OWNSRC, ID_D_SRC, ID_S_EDITOR, ID_S_MODE, ID_S_PAD, ID_S_LANG_RU, ID_S_LANG_EN
};

static const UINT_PTR kTimerDesc = 1;
static const UINT_PTR kTimerEdReturn = 2;               // вернуть фокус игре после редактора шейдеров

// ----------------------------------------------------------------------------
//  Глобальное состояние
// ----------------------------------------------------------------------------
struct Game {
    std::wstring id, name, path, args, category, desc;
    std::vector<std::wstring> shots;      // относительные пути внутри папки screenshots
    bool useShader = false;               // применять шейдер RetroArch (оверлей)
    std::wstring shader;                  // пресет .slangp
    bool ownSrc = false;                  // у игры свой «источник для шейдера»
    int srcMode = 0;                      // номер в kShaderSrcNames
};

static HINSTANCE g_hInst = nullptr;
static HWND g_hwnd = nullptr;
static HWND g_hdrCats, g_hdrGames, g_hdrDesc, g_hdrShots, g_hint;
static HWND g_catList, g_gameList, g_title, g_btnLaunch, g_desc, g_preview, g_thumbs;
static HWND g_btnCatAdd, g_btnCatRename, g_btnCatDelete, g_btnSettings;
static HWND g_btnGameAdd, g_btnGameEdit, g_btnGameDelete;
static HWND g_btnShotAdd, g_btnShotPaste, g_btnShotDelete;
static HFONT g_font, g_fontBold, g_fontTitle;

static int g_dpi = 96;
static int g_fontPt = 9;                    // размер шрифта интерфейса, pt
static std::wstring g_fontName;             // имя шрифта (пусто = системный)
static int g_fontH = 16, g_titleH = 32;     // высота текста (px) обычного и заголовочного шрифта
static int g_thW = 160, g_thH = 90;       // размер миниатюр (масштабируется по DPI)
static int g_w1 = 230, g_w2 = 360;        // ширины левой и средней колонок
static int g_drag = 0, g_dragOff = 0;     // перетаскивание разделителей

static std::wstring g_dataDir, g_shotsDir, g_dataFile, g_catsDir, g_settingsIni;

// ----------------------------------------------------------------------------
//  Журнал: launcher_data\launcher.log (UTF-8, потокобезопасный)
// ----------------------------------------------------------------------------
static std::mutex g_logMutex;
static std::wstring g_logPath;

static void LogRaw(const std::wstring& line) {
    std::lock_guard<std::mutex> lk(g_logMutex);
    if (g_logPath.empty()) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t head[96];
    swprintf_s(head, L"%04d-%02d-%02d %02d:%02d:%02d.%03d [%5lu] ", st.wYear, st.wMonth, st.wDay, st.wHour,
               st.wMinute, st.wSecond, st.wMilliseconds, (unsigned long)GetCurrentThreadId());
    std::wstring full = std::wstring(head) + line + L"\r\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, full.c_str(), (int)full.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return;
    std::string u((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, full.c_str(), (int)full.size(), &u[0], n, nullptr, nullptr);
    HANDLE h = CreateFileW(g_logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz = {};
    DWORD wr = 0;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart == 0) {                  // новый файл: метка UTF-8, чтобы Блокнот открыл верно
        const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
        WriteFile(h, bom, 3, &wr, nullptr);
    }
    WriteFile(h, u.data(), (DWORD)u.size(), &wr, nullptr);
    CloseHandle(h);
}

static void Log(const wchar_t* fmt, ...) {
    if (g_logPath.empty()) return;
    wchar_t buf[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, ARRAYSIZE(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    LogRaw(buf);
}

static void LogInit() {
    g_logPath = g_dataDir + L"\\launcher.log";
    WIN32_FILE_ATTRIBUTE_DATA fa = {};
    if (GetFileAttributesExW(g_logPath.c_str(), GetFileExInfoStandard, &fa)) {
        unsigned long long size = ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        if (size > 2ull * 1024 * 1024)
            MoveFileExW(g_logPath.c_str(), (g_dataDir + L"\\launcher.old.log").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* ep) {
    if (ep && ep->ExceptionRecord)
        Log(L"КРАХ: исключение 0x%08X по адресу %p", (unsigned)ep->ExceptionRecord->ExceptionCode,
            ep->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_CONTINUE_SEARCH;
}
static std::vector<std::wstring> g_cats;
static std::vector<Game> g_games;

static std::wstring g_curCat = kAll;
static std::wstring g_curGameId;
static std::vector<std::wstring> g_catKeys;     // ключ категории для строки listbox
static std::vector<std::wstring> g_listIds;     // id игры для строки списка игр
static std::vector<char> g_listMissing;         // 1 = файл игры не найден
static bool g_rebuilding = false;
static bool g_descDirty = false, g_loading = false;

static std::unique_ptr<Gdiplus::Bitmap> g_previewBmp;
static std::wstring g_previewText;

// --- тема и настройки ---
struct Theme { COLORREF bg, panel, text, hint, border, btn, btnDown, sel, selText; };
static const COLORREF kNoColor = 0xFFFFFFFF;
static int g_themeMode = 0;                         // 0 = тёмная, 1 = светлая
static COLORREF g_userText = kNoColor, g_userSel = kNoColor, g_userBorder = kNoColor;   // свои цвета (kNoColor = по теме)
static bool g_lockCols = false;                     // закрепить колонки
static int g_shaderScale = 100;                   // масштаб вывода шейдера, % (меньше = быстрее)
static int g_shaderSrc = 0;                         // исходное разрешение для шейдера (0 = авто)
static int g_shaderMode = 0;                        // способ наложения: 0 = авто (хук, иначе окно), 1 = только хук, 2 = только окно
static const wchar_t* const kShaderModeNames[] = {
    L"Способ наложения: авто (внутри игры, иначе поверх окна)",
    L"Способ наложения: только внутри игры (хук, как ReShade)",
    L"Способ наложения: только окно поверх игры (прежний)" };
static const wchar_t* const kShaderSrcNames[] = {
    L"Источник для шейдера: Авто (определить увеличение игры)",
    L"Источник для шейдера: как в окне (без уменьшения)",
    L"Источник для шейдера: уменьшить в 2 раза",
    L"Источник для шейдера: уменьшить в 3 раза",
    L"Источник для шейдера: уменьшить в 4 раза",
    L"Источник для шейдера: уменьшить в 5 раз",
    L"Источник для шейдера: уменьшить в 6 раз",
    L"Источник для шейдера: уменьшить в 8 раз",
    L"Источник для шейдера: 240 строк по высоте",
    L"Источник для шейдера: 360 строк по высоте",
    L"Источник для шейдера: 480 строк по высоте",
    L"Источник для шейдера: 540 строк по высоте",
    L"Источник для шейдера: 720 строк по высоте" };

// скриншоты из игры
static bool g_capEnabled = true, g_capWithShader = true;
static UINT g_capKey = VK_SNAPSHOT, g_capMods = 0;      // клавиша (VK_*) и модификаторы (MOD_*)
static int g_capFormat = 0;                             // 0 = PNG, 1 = JPEG, 2 = WebP
static UINT g_edKey = VK_HOME, g_edMods = 0;            // клавиша вызова редактора шейдеров
// вид окон редактора шейдеров (отдельно от остальных окон лаунчера)
static std::wstring g_edFontName;                       // пусто = как у лаунчера
static int g_edFontPt = 0;                              // 0 = как у лаунчера
static COLORREF g_edTextClr = kNoColor, g_edBgClr = kNoColor, g_edLineClr = kNoColor;
static int g_edPadX = 8, g_edPadY = 4;                  // отступ текста от краёв ячейки (px при 96 DPI)
static int g_edInsL[4] = {}, g_edInsR[4] = {};          // сдвиг левого / правого края таблиц (px при 96 DPI)
static int g_edColW[4][6] = {};                         // ширины столбцов (px при 96 DPI; 0 = по умолчанию)
static int g_capRes = 0;                                // номер в kShotRes (0 = как в игре)
static const int kShotRes[][2] = { { 0, 0 }, { 3840, 2160 }, { 2560, 1440 }, { 1920, 1080 },
                                   { 1600, 900 }, { 1280, 720 }, { 854, 480 } };
static const wchar_t* const kShotResNames[] = {
    L"Как в игре (без изменения размера)", L"3840 \u00D7 2160 (4K)", L"2560 \u00D7 1440 (2K)",
    L"1920 \u00D7 1080 (Full HD)", L"1600 \u00D7 900", L"1280 \u00D7 720 (HD)", L"854 \u00D7 480" };
static int g_pref1 = 230, g_pref2 = 360;            // желаемые ширины колонок (px)
static int g_saved1 = 230, g_saved2 = 360;          // из файла, в единицах 96 DPI
static bool g_hasPlacement = false, g_wasMax = false;
static RECT g_placement = {};
static std::wstring g_defaultShader, g_shaderDir, g_settingsFile;
static Theme g_th = {};
static HBRUSH g_brBg = nullptr, g_brPanel = nullptr;

// перетаскивание категорий (номера - строки списка, 0 = «Все игры»)
static bool g_catPress = false, g_catDragging = false;
static int g_catDragFrom = -1, g_catDragTarget = -1;
static POINT g_catPressPt = {};

static int S(int v) { return MulDiv(v, g_dpi, 96); }
static int IMin(int a, int b) { return a < b ? a : b; }
static int IMax(int a, int b) { return a > b ? a : b; }
// масштаб по размеру шрифта: диалоги и кнопки растут вместе с шрифтом
static int FS(int v) { return MulDiv(S(v), IMax(g_fontPt, 9), 9); }

// ----------------------------------------------------------------------------
//  Строки / файлы
// ----------------------------------------------------------------------------
static std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

static std::wstring Esc(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'\\') o += L"\\\\";
        else if (c == L'\n') o += L"\\n";
        else if (c == L'\r') continue;
        else o += c;
    }
    return o;
}

static std::wstring Unesc(const std::wstring& s) {
    std::wstring o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            wchar_t n = s[++i];
            o += (n == L'n') ? L'\n' : n;
        } else {
            o += s[i];
        }
    }
    return o;
}

static std::wstring ToCRLF(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'\n') o += L"\r\n"; else o += c;
    }
    return o;
}

static std::wstring RandomId() {
    static std::mt19937_64 rng(
        (unsigned long long)GetTickCount64() ^ ((unsigned long long)GetCurrentProcessId() << 20) ^
        (unsigned long long)std::random_device{}());
    wchar_t buf[40];
    swprintf_s(buf, L"%016llx", (unsigned long long)rng());
    return buf;
}

static std::wstring FileDir(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? L"" : p.substr(0, i);
}

static std::wstring FileName(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? p : p.substr(i + 1);
}

static std::wstring FileStem(const std::wstring& p) {
    std::wstring n = FileName(p);
    size_t i = n.find_last_of(L'.');
    return i == std::wstring::npos || i == 0 ? n : n.substr(0, i);
}

static std::wstring FileExt(const std::wstring& p) {      // в нижнем регистре, с точкой
    std::wstring n = FileName(p);
    size_t i = n.find_last_of(L'.');
    if (i == std::wstring::npos) return L"";
    std::wstring e = n.substr(i);
    for (auto& c : e) c = (wchar_t)towlower(c);
    return e;
}

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool IsImageExt(const std::wstring& ext) {
    return ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" ||
           ext == L".gif" || ext == L".tif" || ext == L".tiff" || ext == L".webp";
}

static std::wstring GetText(HWND h) {
    int len = GetWindowTextLengthW(h);
    std::wstring t(len, L'\0');
    if (len > 0) GetWindowTextW(h, &t[0], len + 1);
    return t;
}

static void DeleteDirTree(const std::wstring& dir) {
    std::wstring from = dir;
    from.push_back(L'\0');                    // нужен двойной нуль в конце
    SHFILEOPSTRUCTW op = {};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_NO_UI | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    SHFileOperationW(&op);
}

static std::vector<std::wstring> DropPaths(HDROP hd) {
    std::vector<std::wstring> v;
    UINT n = DragQueryFileW(hd, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n; ++i) {
        UINT len = DragQueryFileW(hd, i, nullptr, 0);
        std::wstring s(len, L'\0');
        DragQueryFileW(hd, i, &s[0], len + 1);
        v.push_back(s);
    }
    DragFinish(hd);
    return v;
}

static void Warn(const std::wstring& m) {
    Log(L"Предупреждение: %ls", m.c_str());
    MessageBoxW(g_hwnd, m.c_str(), kAppTitle, MB_ICONWARNING | MB_OK);
}

// ----------------------------------------------------------------------------
//  Хранилище (простой текстовый формат UTF-8)
// ----------------------------------------------------------------------------
static std::string ReadAllBytes(const std::wstring& path);
static void WriteFileAtomic(const std::wstring& path, const std::wstring& text);

// старый общий library.dat (только для переноса в INI-файлы категорий)
static bool LibLoadLegacy() {
    g_cats.clear();
    g_games.clear();
    HANDLE h = CreateFileW(g_dataFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string data;
    DWORD size = GetFileSize(h, nullptr);
    if (size != INVALID_FILE_SIZE && size > 0) {
        data.resize(size);
        DWORD rd = 0;
        ReadFile(h, &data[0], size, &rd, nullptr);
        data.resize(rd);
    }
    CloseHandle(h);

    std::wstring text = Utf8ToW(data);
    size_t pos = 0;
    Game* cur = nullptr;
    while (pos < text.size()) {
        size_t e = text.find(L'\n', pos);
        if (e == std::wstring::npos) e = text.size();
        std::wstring line = text.substr(pos, e - pos);
        pos = e + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        if (line.size() < 2 || line[1] != L'\t') continue;
        wchar_t tag = line[0];
        std::wstring v = line.substr(2);
        switch (tag) {
        case L'C': g_cats.push_back(Unesc(v)); break;
        case L'G': g_games.emplace_back(); cur = &g_games.back(); cur->id = v; break;
        case L'n': if (cur) cur->name = Unesc(v); break;
        case L'p': if (cur) cur->path = Unesc(v); break;
        case L'a': if (cur) cur->args = Unesc(v); break;
        case L'c': if (cur) cur->category = Unesc(v); break;
        case L'd': if (cur) cur->desc = Unesc(v); break;
        case L'r': if (cur) cur->useShader = (v == L"1"); break;
        case L'h': if (cur) cur->shader = Unesc(v); break;
        case L's': if (cur) cur->shots.push_back(Unesc(v)); break;
        }
    }
    return true;
}

static Game* FindGame(const std::wstring& id) {
    if (id.empty()) return nullptr;
    for (auto& g : g_games) if (g.id == id) return &g;
    return nullptr;
}

static std::vector<const Game*> GamesIn(const std::wstring& cat) {
    std::vector<const Game*> r;
    for (const auto& g : g_games) {
        if (cat == kAll || (cat == kUncat && g.category.empty()) || g.category == cat)
            r.push_back(&g);
    }
    std::sort(r.begin(), r.end(), [](const Game* a, const Game* b) {
        return lstrcmpiW(a->name.c_str(), b->name.c_str()) < 0;
    });
    return r;
}

static bool IsRealCat(const std::wstring& c) { return c != kAll && c != kUncat; }

static std::wstring CatTitle(const std::wstring& key) {
    if (key == kAll) return TR(kAllTitle);
    if (key == kUncat) return TR(kUncatTitle);
    return key;
}

static std::wstring ValidateCat(const std::wstring& name, const std::wstring& ignore) {
    if (name.empty()) return TR(L"Название категории не может быть пустым.");
    if (name.compare(0, 2, L"<<") == 0 || lstrcmpiW(name.c_str(), kAllTitle) == 0 ||
        lstrcmpiW(name.c_str(), kUncatTitle) == 0 || lstrcmpiW(name.c_str(), TR(kAllTitle)) == 0 ||
        lstrcmpiW(name.c_str(), TR(kUncatTitle)) == 0)
        return TR(L"Это название зарезервировано.");
    for (const auto& c : g_cats)
        if (lstrcmpiW(c.c_str(), name.c_str()) == 0 && c != ignore)
            return TR(L"Такая категория уже есть.");
    return L"";
}

static std::wstring ShotPath(const std::wstring& rel) { return g_shotsDir + L"\\" + rel; }

// ----------------------------------------------------------------------------
//  Хранилище: каждая категория - в своём INI-файле (launcher_data\categories\*.ini).
//  В файле лежат настройки категории (имя, порядок) и все её игры (путь, аргументы,
//  описание, шейдер, список скриншотов). Игры без категории - в отдельном файле.
// ----------------------------------------------------------------------------
static std::wstring LowerW(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

// --- простой INI-парсер / писатель ---
struct IniSection {
    std::wstring name;
    std::vector<std::pair<std::wstring, std::wstring>> kv;
};

// Экранируем только перевод строки и "\\" перед "n" / "\\", чтобы пути читались как есть.
static std::wstring IniEsc(const std::wstring& s) {
    std::wstring o;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (c == L'\r') continue;
        if (c == L'\n') { o += L"\\n"; continue; }
        if (c == L'\\' && i + 1 < s.size() && (s[i + 1] == L'n' || s[i + 1] == L'\\')) { o += L"\\\\"; continue; }
        o += c;
    }
    return o;
}

static std::wstring IniUnesc(const std::wstring& s) {
    std::wstring o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            if (s[i + 1] == L'n') { o += L'\n'; ++i; continue; }
            if (s[i + 1] == L'\\') { o += L'\\'; ++i; continue; }
        }
        o += s[i];
    }
    return o;
}

static std::vector<IniSection> IniParse(const std::wstring& text) {
    std::vector<IniSection> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find(L'\n', pos);
        if (e == std::wstring::npos) e = text.size();
        std::wstring line = text.substr(pos, e - pos);
        pos = e + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        std::wstring t = Trim(line);
        if (t.empty() || t[0] == L';' || t[0] == L'#') continue;
        if (t.front() == L'[' && t.back() == L']') {
            IniSection s;
            s.name = t.substr(1, t.size() - 2);
            out.push_back(s);
            continue;
        }
        size_t eq = line.find(L'=');
        if (eq == std::wstring::npos || out.empty()) continue;
        out.back().kv.push_back(std::make_pair(Trim(line.substr(0, eq)), IniUnesc(line.substr(eq + 1))));
    }
    return out;
}

static const std::wstring* IniFind(const IniSection& s, const std::wstring& key) {
    for (const auto& p : s.kv)
        if (lstrcmpiW(p.first.c_str(), key.c_str()) == 0) return &p.second;
    return nullptr;
}

static std::wstring IniGet(const IniSection& s, const wchar_t* key, const wchar_t* def = L"") {
    const std::wstring* v = IniFind(s, key);
    return v ? *v : std::wstring(def);
}

// --- имена файлов и папок ---
static std::wstring SanitizeName(const std::wstring& in) {
    std::wstring o;
    for (wchar_t c : in) {
        if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) o += L'_';
        else o += c;
    }
    size_t a = 0;
    while (a < o.size() && o[a] == L' ') ++a;
    o = o.substr(a);
    if (o.size() > 80) o.resize(80);
    while (!o.empty() && (o.back() == L' ' || o.back() == L'.')) o.pop_back();
    if (o.empty()) o = L"_";
    static const wchar_t* reserved[] = { L"CON", L"PRN", L"AUX", L"NUL", L"COM1", L"COM2", L"COM3", L"COM4",
                                         L"LPT1", L"LPT2", L"LPT3", L"LPT4" };
    for (const wchar_t* r : reserved)
        if (lstrcmpiW(o.c_str(), r) == 0) o += L"_";
    return o;
}

// --- папки скриншотов: название = название игры, файлы screen_1, screen_2, ... ---
static std::wstring ShotFolderOf(const Game& g) {
    if (g.shots.empty()) return L"";
    size_t i = g.shots[0].find(L'\\');
    return i == std::wstring::npos ? std::wstring() : g.shots[0].substr(0, i);
}

static std::wstring DesiredShotFolder(const Game& g) {
    std::wstring base = SanitizeName(g.name);
    std::set<std::wstring> others;
    for (const auto& o : g_games) {
        if (o.id == g.id) continue;
        std::wstring f = ShotFolderOf(o);
        if (!f.empty()) others.insert(LowerW(f));
    }
    std::wstring cand = base;
    int k = 2;
    while (others.count(LowerW(cand))) cand = base + L" (" + std::to_wstring(k++) + L")";
    return cand;
}

// переименовать файлы в screen_1, screen_2, ... (без дыр в нумерации); true, если что-то изменилось
static bool RenumberShots(Game& g) {
    if (g.shots.empty()) return false;
    std::wstring folder = ShotFolderOf(g);
    std::wstring prefix = folder.empty() ? std::wstring() : folder + L"\\";

    std::vector<std::wstring> existing;
    for (const auto& rel : g.shots)
        if (FileExists(ShotPath(rel))) existing.push_back(rel);       // пропавшие файлы выбрасываем
    bool changed = existing.size() != g.shots.size();

    std::vector<std::wstring> target(existing.size());
    for (size_t i = 0; i < existing.size(); ++i)
        target[i] = prefix + L"screen_" + std::to_wstring(i + 1) + FileExt(existing[i]);

    // фаза 1: всё, что меняет имя, уходит во временные имена (чтобы имена не пересеклись)
    std::vector<char> moved(existing.size(), 0);
    for (size_t i = 0; i < existing.size(); ++i) {
        if (existing[i] == target[i]) continue;
        if (MoveFileExW(ShotPath(existing[i]).c_str(), (ShotPath(existing[i]) + L".tmp").c_str(),
                        MOVEFILE_REPLACE_EXISTING))
            moved[i] = 1;
        else
            target[i] = existing[i];                                  // не получилось - оставляем как есть
    }
    // фаза 2: временные имена -> итоговые
    for (size_t i = 0; i < existing.size(); ++i) {
        if (!moved[i]) continue;
        if (!MoveFileExW((ShotPath(existing[i]) + L".tmp").c_str(), ShotPath(target[i]).c_str(),
                         MOVEFILE_REPLACE_EXISTING)) {
            MoveFileExW((ShotPath(existing[i]) + L".tmp").c_str(), ShotPath(existing[i]).c_str(),
                        MOVEFILE_REPLACE_EXISTING);                   // откат
            target[i] = existing[i];
        }
        changed = true;
    }
    g.shots = target;
    return changed;
}

// папка скриншотов должна называться как игра; true, если что-то переименовано
static bool g_lastShotFolderMoveFailed = false;

static bool SyncShotFolder(Game& g) {
    g_lastShotFolderMoveFailed = false;
    if (g.shots.empty()) return false;
    bool changed = false;
    std::wstring cur = ShotFolderOf(g), want = DesiredShotFolder(g);
    if (!cur.empty() && cur != want) {
        std::wstring from = g_shotsDir + L"\\" + cur, to = g_shotsDir + L"\\" + want;
        if (MoveFileExW(from.c_str(), to.c_str(), 0)) {
            for (auto& rel : g.shots) {
                size_t i = rel.find(L'\\');
                if (i != std::wstring::npos) rel = want + rel.substr(i);
            }
        } else {                                       // папка занята (например, открыта в Проводнике): переносим файлы по одному
            SHCreateDirectoryExW(nullptr, to.c_str(), nullptr);
            bool all = true;
            for (auto& rel : g.shots) {
                size_t i = rel.find(L'\\');
                if (i == std::wstring::npos) continue;
                std::wstring nrel = want + rel.substr(i);
                if (MoveFileExW(ShotPath(rel).c_str(), ShotPath(nrel).c_str(),
                                MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING))
                    rel = nrel;
                else
                    all = false;
            }
            if (all) RemoveDirectoryW(from.c_str());
            else g_lastShotFolderMoveFailed = true;
        }
        changed = true;
    }
    if (!g_lastShotFolderMoveFailed && RenumberShots(g)) changed = true;
    return changed;
}

static bool ShotNumberExists(const std::wstring& dir, int n) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\screen_" + std::to_wstring(n) + L".*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return true;
}

// путь (относительно screenshots\) для нового скриншота игры: <Название игры>\screen_N.<ext>
static std::wstring NewShotRel(Game* g, const std::wstring& ext) {
    std::wstring folder = ShotFolderOf(*g);
    if (folder.empty()) folder = DesiredShotFolder(*g);
    std::wstring dir = g_shotsDir + L"\\" + folder;
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    int n = (int)g->shots.size() + 1;
    while (ShotNumberExists(dir, n)) ++n;
    return folder + L"\\screen_" + std::to_wstring(n) + ext;
}

// --- сохранение / загрузка ---
static std::wstring GameIniText(const Game& g) {
    std::wstring t = L"\r\n[Game:" + g.id + L"]\r\n";
    auto kv = [&](const std::wstring& k, const std::wstring& v) { t += k + L"=" + IniEsc(v) + L"\r\n"; };
    kv(L"Name", g.name);
    kv(L"Path", g.path);
    kv(L"Args", g.args);
    kv(L"Description", g.desc);
    if (g.useShader) kv(L"UseShader", L"1");
    if (!g.shader.empty()) kv(L"Shader", g.shader);
    if (g.ownSrc) {                                          // свой источник для шейдера у этой игры
        kv(L"OwnShaderSource", L"1");
        kv(L"ShaderSource", std::to_wstring(g.srcMode));
    }
    for (size_t i = 0; i < g.shots.size(); ++i) kv(L"Screenshot" + std::to_wstring(i + 1), g.shots[i]);
    return t;
}

static Game GameFromIni(const IniSection& s) {
    Game g;
    g.id = s.name.size() > 5 ? s.name.substr(5) : RandomId();
    g.name = IniGet(s, L"Name", L"Без названия");
    g.path = IniGet(s, L"Path");
    g.args = IniGet(s, L"Args");
    g.desc = IniGet(s, L"Description");
    g.useShader = IniGet(s, L"UseShader") == L"1";
    g.shader = IniGet(s, L"Shader");
    g.ownSrc = IniGet(s, L"OwnShaderSource") == L"1";
    g.srcMode = IMax(0, IMin(_wtoi(IniGet(s, L"ShaderSource", L"0").c_str()), (int)ARRAYSIZE(kShaderSrcNames) - 1));
    for (int i = 1;; ++i) {
        const std::wstring* v = IniFind(s, L"Screenshot" + std::to_wstring(i));
        if (!v) break;
        g.shots.push_back(*v);
    }
    return g;
}

static std::map<std::wstring, std::string> g_iniCache;         // что уже записано на диск

static void LibSave(bool purgeStale = true) {
    SHCreateDirectoryExW(nullptr, g_catsDir.c_str(), nullptr);

    std::set<std::wstring> usedNames;
    auto fileFor = [&](const std::wstring& base) {
        std::wstring n = base;
        int k = 2;
        while (usedNames.count(LowerW(n))) n = base + L"_" + std::to_wstring(k++);
        usedNames.insert(LowerW(n));
        return g_catsDir + L"\\" + n + L".ini";
    };

    std::vector<std::pair<std::wstring, std::wstring>> files;      // путь, содержимое
    std::set<std::wstring> known(g_cats.begin(), g_cats.end());
    for (size_t i = 0; i < g_cats.size(); ++i) {
        std::wstring t = L"; Game Launcher: настройки категории и её игры\r\n[Category]\r\nName=" +
                         IniEsc(g_cats[i]) + L"\r\nOrder=" + std::to_wstring(i) + L"\r\n";
        for (const auto& g : g_games)
            if (g.category == g_cats[i]) t += GameIniText(g);
        files.push_back(std::make_pair(fileFor(SanitizeName(g_cats[i])), t));
    }
    std::wstring u = L"; Game Launcher: игры без категории\r\n[Category]\r\nKind=Uncategorized\r\n";
    for (const auto& g : g_games)
        if (!known.count(g.category)) u += GameIniText(g);
    files.push_back(std::make_pair(fileFor(L"_Без категории"), u));

    std::set<std::wstring> keep;
    for (const auto& f : files) {
        keep.insert(LowerW(f.first));
        std::string u8 = WToUtf8(f.second);
        auto it = g_iniCache.find(f.first);
        if (it != g_iniCache.end() && it->second == u8) continue;    // файл не менялся
        WriteFileAtomic(f.first, f.second);
        g_iniCache[f.first] = u8;
    }

    // файлы удалённых и переименованных категорий удаляем (при запуске ничего лишнего не трогаем)
    if (!purgeStale) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_catsDir + L"\\*.ini").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || FileExt(fd.cFileName) != L".ini") continue;
            std::wstring full = g_catsDir + L"\\" + fd.cFileName;
            if (keep.count(LowerW(full))) continue;
            DeleteFileW(full.c_str());
            g_iniCache.erase(full);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

static bool AnyCategoryFile() {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_catsDir + L"\\*.ini").c_str(), &fd);
    bool any = false;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && FileExt(fd.cFileName) == L".ini") { any = true; break; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return any;
}

// убираем .bak, которые оставляли прошлые версии лаунчера
static void CleanupOldBackups() {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_catsDir + L"\\*.bak").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && n.size() > 8 &&
                LowerW(n.substr(n.size() - 8)) == L".ini.bak")
                DeleteFileW((g_catsDir + L"\\" + n).c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    DeleteFileW((g_dataFile + L".bak").c_str());
}

static void LibLoad() {
    g_cats.clear();
    g_games.clear();

    struct CatFile {
        std::wstring name;
        int order = 1 << 30;
        bool uncat = false;
        std::vector<Game> games;
    };
    std::vector<CatFile> cfs;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_catsDir + L"\\*.ini").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || FileExt(fd.cFileName) != L".ini") continue;
            auto secs = IniParse(Utf8ToW(ReadAllBytes(g_catsDir + L"\\" + fd.cFileName)));
            CatFile cf;
            bool hasCat = false;
            for (const auto& s : secs) {
                if (lstrcmpiW(s.name.c_str(), L"Category") == 0) {
                    hasCat = true;
                    cf.name = IniGet(s, L"Name");
                    cf.order = _wtoi(IniGet(s, L"Order", L"1073741824").c_str());
                    cf.uncat = lstrcmpiW(IniGet(s, L"Kind").c_str(), L"Uncategorized") == 0;
                } else if (s.name.compare(0, 5, L"Game:") == 0) {
                    cf.games.push_back(GameFromIni(s));
                }
            }
            if (hasCat) cfs.push_back(cf);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    bool found = !cfs.empty(), migrated = false;
    if (found) {
        std::stable_sort(cfs.begin(), cfs.end(), [](const CatFile& a, const CatFile& b) { return a.order < b.order; });
        for (auto& cf : cfs) {
            std::wstring cat;
            if (!cf.uncat && !cf.name.empty()) {
                for (const auto& c : g_cats)
                    if (lstrcmpiW(c.c_str(), cf.name.c_str()) == 0) cat = c;
                if (cat.empty()) { g_cats.push_back(cf.name); cat = cf.name; }
            }
            for (auto& g : cf.games) { g.category = cat; g_games.push_back(g); }
        }
    } else if (LibLoadLegacy()) {                          // старый общий library.dat
        migrated = true;
    } else {
        g_cats = { L"Экшен", L"RPG", L"Стратегии" };
    }

    bool changed = false;
    for (auto& g : g_games)
        if (SyncShotFolder(g)) changed = true;
    if (!found || changed) LibSave(false);
    if (migrated && AnyCategoryFile()) DeleteFileW(g_dataFile.c_str());    // всё перенесено в INI - старый файл не нужен
    if (found || migrated) CleanupOldBackups();
}


// ----------------------------------------------------------------------------
//  GDI+: загрузка и отрисовка изображений
// ----------------------------------------------------------------------------
// Загружает копию картинки в память, чтобы не держать файл заблокированным.
// WebP GDI+ не умеет: читаем через WIC (нужен кодек WebP, в Windows 11 он есть)
static std::unique_ptr<Gdiplus::Bitmap> LoadBitmapWic(const std::wstring& path) {
    ComPtr<IWICImagingFactory> fac;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))))
        return nullptr;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(fac->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)))
        return nullptr;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(dec->GetFrame(0, &frame)) || FAILED(fac->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                WICBitmapPaletteTypeCustom)))
        return nullptr;
    UINT w = 0, h = 0;
    conv->GetSize(&w, &h);
    if (!w || !h) return nullptr;
    std::vector<BYTE> buf((size_t)w * h * 4);
    if (FAILED(conv->CopyPixels(nullptr, w * 4, (UINT)buf.size(), buf.data()))) return nullptr;
    Gdiplus::Bitmap tmp((INT)w, (INT)h, (INT)(w * 4), PixelFormat32bppPARGB, buf.data());
    std::unique_ptr<Gdiplus::Bitmap> copy(new Gdiplus::Bitmap((INT)w, (INT)h, PixelFormat32bppPARGB));
    {
        Gdiplus::Graphics g(copy.get());
        g.DrawImage(&tmp, 0, 0, (INT)w, (INT)h);
    }
    return copy;
}

static std::unique_ptr<Gdiplus::Bitmap> LoadBitmapCopy(const std::wstring& path) {
    if (FileExt(path) == L".webp") return LoadBitmapWic(path);
    Gdiplus::Bitmap src(path.c_str(), FALSE);
    if (src.GetLastStatus() != Gdiplus::Ok || src.GetWidth() == 0 || src.GetHeight() == 0)
        return nullptr;
    std::unique_ptr<Gdiplus::Bitmap> copy(
        new Gdiplus::Bitmap(src.GetWidth(), src.GetHeight(), PixelFormat32bppPARGB));
    {
        Gdiplus::Graphics g(copy.get());
        g.DrawImage(&src, 0, 0, (INT)src.GetWidth(), (INT)src.GetHeight());
    }
    return copy;
}

static void DrawFitted(Gdiplus::Graphics& g, Gdiplus::Bitmap* bmp, int w, int h, int pad) {
    double iw = (double)bmp->GetWidth(), ih = (double)bmp->GetHeight();
    double s = (double)(w - 2 * pad) / iw;
    double s2 = (double)(h - 2 * pad) / ih;
    if (s2 < s) s = s2;
    if (s <= 0) return;
    int dw = (int)(iw * s), dh = (int)(ih * s);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.DrawImage(bmp, (w - dw) / 2, (h - dh) / 2, dw, dh);
}

static HBITMAP MakeThumb(const std::wstring& path, int tw, int th) {
    auto img = LoadBitmapCopy(path);
    Gdiplus::Bitmap thumb(tw, th, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&thumb);
        g.Clear(Gdiplus::Color(255, 30, 30, 30));
        if (img) DrawFitted(g, img.get(), tw, th, 2);
    }
    HBITMAP hb = nullptr;
    thumb.GetHBITMAP(Gdiplus::Color(255, 30, 30, 30), &hb);
    if (!hb) {
        HDC dc = GetDC(nullptr);
        hb = CreateCompatibleBitmap(dc, tw, th);
        ReleaseDC(nullptr, dc);
    }
    return hb;
}

// Рисует картинку (или текст-заглушку) по центру прямоугольника, с двойной буферизацией.
static void PaintFit(HDC hdc, const RECT& rc, Gdiplus::Bitmap* bmp, const std::wstring& text) {
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP hb = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old = SelectObject(mem, hb);

    RECT r0 = { 0, 0, w, h };
    HBRUSH br = CreateSolidBrush(g_themeMode == 0 ? RGB(30, 30, 30) : RGB(255, 255, 255));   // в светлой теме фон белый
    FillRect(mem, &r0, br);
    DeleteObject(br);

    if (bmp) {
        Gdiplus::Graphics g(mem);
        DrawFitted(g, bmp, w, h, 0);
    } else if (!text.empty()) {
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, g_themeMode == 0 ? RGB(150, 150, 150) : RGB(110, 110, 110));
        HGDIOBJ oldFont = SelectObject(mem, g_font);
        RECT tr = r0;
        tr.left += S(10); tr.right -= S(10);
        DrawTextW(mem, text.c_str(), -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_CENTER);
        int th = tr.bottom - tr.top;
        RECT t2 = r0;
        t2.left += S(10); t2.right -= S(10);
        t2.top = (h - th) / 2;
        t2.bottom = t2.top + th;
        DrawTextW(mem, text.c_str(), -1, &t2, DT_WORDBREAK | DT_CENTER);
        SelectObject(mem, oldFont);
    }
    BitBlt(hdc, rc.left, rc.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(hb);
    DeleteDC(mem);
}

// ----------------------------------------------------------------------------
//  Темы оформления и настройки
// ----------------------------------------------------------------------------
static COLORREF DefaultText(int mode) { return mode == 0 ? RGB(235, 235, 235) : RGB(20, 20, 20); }
static COLORREF DefaultSel(int mode)  { return mode == 0 ? RGB(0, 95, 184) : RGB(0, 120, 215); }
static COLORREF DefaultBorder(int mode) { return mode == 0 ? RGB(85, 85, 85) : RGB(170, 170, 170); }

static COLORREF Contrast(COLORREF c) {
    int lum = (GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114) / 1000;
    return lum > 140 ? RGB(0, 0, 0) : RGB(255, 255, 255);
}

static void RecomputeTheme() {
    bool dark = g_themeMode == 0;
    g_th.bg      = dark ? RGB(32, 32, 32)    : RGB(240, 240, 240);
    g_th.panel   = dark ? RGB(45, 45, 45)    : RGB(255, 255, 255);
    g_th.hint    = dark ? RGB(150, 150, 150) : RGB(105, 105, 105);
    g_th.border  = g_userBorder != kNoColor ? g_userBorder : DefaultBorder(g_themeMode);
    g_th.btn     = dark ? RGB(60, 60, 60)    : RGB(225, 225, 225);
    g_th.btnDown = dark ? RGB(84, 84, 84)    : RGB(200, 200, 200);
    g_th.text    = g_userText != kNoColor ? g_userText : DefaultText(g_themeMode);
    g_th.sel     = g_userSel != kNoColor ? g_userSel : DefaultSel(g_themeMode);
    g_th.selText = Contrast(g_th.sel);

    if (g_brBg) DeleteObject(g_brBg);
    if (g_brPanel) DeleteObject(g_brPanel);
    g_brBg = CreateSolidBrush(g_th.bg);
    g_brPanel = CreateSolidBrush(g_th.panel);
}

// тёмный/светлый заголовок окна (Windows 10 2004+ / Windows 11)
static void ApplyTitleBar(HWND h) {
    BOOL dark = g_themeMode == 0;
    DwmSetWindowAttribute(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    SetWindowPos(h, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

static void ThemeCtl(HWND h, const wchar_t* darkName, const wchar_t* lightName) {
    SetWindowTheme(h, g_themeMode == 0 ? darkName : lightName, nullptr);
}

// единая раскраска STATIC / EDIT / LISTBOX для главного окна и диалогов
static LRESULT OnCtlColor(UINT msg, HDC dc, HWND ctl) {
    wchar_t cls[16] = {};
    GetClassNameW(ctl, cls, 16);
    bool isEdit = lstrcmpiW(cls, L"Edit") == 0;
    bool panel = (msg != WM_CTLCOLORSTATIC) || isEdit;
    bool dim = !IsWindowEnabled(ctl) || GetDlgCtrlID(ctl) == ID_HINT;
    SetBkColor(dc, panel ? g_th.panel : g_th.bg);
    SetTextColor(dc, dim ? g_th.hint : g_th.text);
    return (LRESULT)(panel ? g_brPanel : g_brBg);
}

// отрисовка кнопки (BS_OWNERDRAW) в цветах темы
static void DrawThemedButton(const DRAWITEMSTRUCT* d, COLORREF face, bool leftAlign) {
    HDC dc = d->hDC;
    RECT rc = d->rcItem;
    bool down = (d->itemState & ODS_SELECTED) != 0;
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    bool focus = (d->itemState & ODS_FOCUS) != 0;

    FillRect(dc, &rc, g_brBg);
    bool custom = face != kNoColor;
    COLORREF f = custom ? face : (down ? g_th.btnDown : g_th.btn);
    if (custom && down)
        f = RGB(GetRValue(f) * 8 / 10, GetGValue(f) * 8 / 10, GetBValue(f) * 8 / 10);

    HBRUSH br = CreateSolidBrush(f);
    COLORREF fcol = focus ? g_th.sel : g_th.border;
    if (focus && f == g_th.sel) fcol = g_th.selText;             // кнопка залита цветом выделения (активная вкладка) - рамку делаем контрастной
    HPEN pen = CreatePen(PS_SOLID, focus ? IMax(2, S(2)) : 1, fcol);   // фокус хорошо виден и при управлении геймпадом
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, S(6), S(6));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);

    std::wstring t = GetText(d->hwndItem);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, dis ? g_th.hint : (custom ? Contrast(f) : g_th.text));
    HGDIOBJ of = SelectObject(dc, g_font);
    RECT tr = rc;
    tr.left += S(8);
    tr.right -= S(8);
    DrawTextW(dc, t.c_str(), -1, &tr,
              (leftAlign ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

// высота строки в списке категорий зависит от размера шрифта
static int CatItemHeight() { return IMax(S(28), g_fontH + S(12)); }

// Фокус внутри элемента (у выпадающего списка фокус может быть у его дочернего окна)
// и окно элемента сейчас активно: у неактивного окна подсветки фокуса быть не должно.
static bool FocusActive(HWND c) {
    HWND f = GetFocus();
    if (!f || (f != c && !IsChild(c, f))) return false;
    return GetActiveWindow() == GetAncestor(c, GA_ROOT);
}

// Рамка вокруг дочернего элемента: внутреннее кольцо 1 px цветом линий, снаружи ещё одно кольцо.
// Элемент с фокусом обводится двумя кольцами цвета выделения. Без фокуса внешнее кольцо закрашивается
// цветом фона - иначе после перерисовки без стирания от прежней рамки оставались «лёгкие очертания».
static void DrawFocusFrame(HWND parent, HWND c, HDC dc, COLORREF line) {
    RECT r;
    GetWindowRect(c, &r);
    MapWindowPoints(nullptr, parent, (POINT*)&r, 2);
    InflateRect(&r, 1, 1);
    bool focus = FocusActive(c);
    HBRUSH b = CreateSolidBrush(focus ? g_th.sel : line);
    FrameRect(dc, &r, b);
    DeleteObject(b);
    InflateRect(&r, 1, 1);
    b = CreateSolidBrush(focus ? g_th.sel : g_th.bg);
    FrameRect(dc, &r, b);
    DeleteObject(b);
}

// рамка вокруг дочернего элемента (1 px снаружи) цветом рамок темы
static void FrameChild(HWND parent, HWND c, HDC dc) { DrawFocusFrame(parent, c, dc, g_th.border); }

// создаёт шрифты из выбранных в настройках имени и размера
static void BuildFonts() {
    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    if (g_fontName.empty()) g_fontName = ncm.lfMessageFont.lfFaceName;
    if (g_fontPt < 6) g_fontPt = 9;

    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfWeight = FW_NORMAL;
    wcsncpy_s(lf.lfFaceName, g_fontName.c_str(), _TRUNCATE);
    lf.lfHeight = -MulDiv(g_fontPt, g_dpi, 72);
    HFONT f = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_BOLD;
    HFONT b = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(IMin(g_fontPt * 2, 28), g_dpi, 72);
    HFONT t = CreateFontIndirectW(&lf);

    HDC dc = GetDC(nullptr);
    TEXTMETRICW tm = {};
    HGDIOBJ old = SelectObject(dc, f);
    GetTextMetricsW(dc, &tm);
    g_fontH = tm.tmHeight;
    SelectObject(dc, t);
    GetTextMetricsW(dc, &tm);
    g_titleH = tm.tmHeight;
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);

    g_font = f;
    g_fontBold = b;
    g_fontTitle = t;
}

// отрисовка строки списка категорий (LBS_OWNERDRAWFIXED), с индикатором перетаскивания
static void DrawCatItem(const DRAWITEMSTRUCT* d) {
    if (d->itemID == (UINT)-1) return;
    bool sel = (d->itemState & ODS_SELECTED) != 0;
    bool dragSrc = g_catDragging && (int)d->itemID == g_catDragFrom;
    HBRUSH br = CreateSolidBrush(sel ? g_th.sel : g_th.panel);
    FillRect(d->hDC, &d->rcItem, br);
    DeleteObject(br);

    int len = (int)SendMessageW(d->hwndItem, LB_GETTEXTLEN, d->itemID, 0);
    if (len > 0) {
        std::wstring t(len, L'\0');
        SendMessageW(d->hwndItem, LB_GETTEXT, d->itemID, (LPARAM)&t[0]);
        SetBkMode(d->hDC, TRANSPARENT);
        SetTextColor(d->hDC, dragSrc ? g_th.hint : (sel ? g_th.selText : g_th.text));
        HGDIOBJ of = SelectObject(d->hDC, g_font);
        RECT tr = d->rcItem;
        tr.left += S(10);
        DrawTextW(d->hDC, t.c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(d->hDC, of);
    }
    if (g_catDragging && (int)d->itemID == g_catDragTarget && g_catDragTarget != g_catDragFrom) {
        RECT ln = d->rcItem;                              // линия: куда встанет перетаскиваемая категория
        int th = IMax(2, S(2));
        if (g_catDragFrom > g_catDragTarget) ln.bottom = ln.top + th;
        else ln.top = ln.bottom - th;
        HBRUSH lb = CreateSolidBrush(g_th.text);
        FillRect(d->hDC, &ln, lb);
        DeleteObject(lb);
    }
}

// применить текущую тему ко всем элементам главного окна
static void ApplyThemeAll() {
    RecomputeTheme();
    ApplyTitleBar(g_hwnd);

    const wchar_t* ln = g_themeMode == 0 ? L"DarkMode_Explorer" : L"Explorer";
    HWND lists[] = { g_catList, g_gameList, g_thumbs };
    for (HWND h : lists) SetWindowTheme(h, ln, nullptr);
    if (g_themeMode == 0) SetWindowTheme(g_desc, L"DarkMode_Explorer", nullptr);
    else SetWindowTheme(g_desc, nullptr, nullptr);

    HWND lvs[] = { g_gameList, g_thumbs };
    for (HWND h : lvs) {
        ListView_SetBkColor(h, g_th.panel);
        ListView_SetTextBkColor(h, g_th.panel);
        ListView_SetTextColor(h, g_th.text);
    }
    RedrawWindow(g_hwnd, nullptr, nullptr,
                 RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

// --- файл настроек (settings.dat) ---
static std::string ReadAllBytes(const std::wstring& path) {
    std::string data;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return data;
    DWORD size = GetFileSize(h, nullptr);
    if (size != INVALID_FILE_SIZE && size > 0) {
        data.resize(size);
        DWORD rd = 0;
        ReadFile(h, &data[0], size, &rd, nullptr);
        data.resize(rd);
    }
    CloseHandle(h);
    return data;
}

static void WriteFileAtomic(const std::wstring& path, const std::wstring& text) {
    std::string u = WToUtf8(text);
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, u.data(), (DWORD)u.size(), &written, nullptr);
    CloseHandle(h);
    MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

static std::wstring ColToStr(COLORREF c) {
    return c == kNoColor ? L"-1" : std::to_wstring((unsigned long)c);
}

static COLORREF StrToCol(const std::wstring& s) {
    if (s.empty() || s == L"-1") return kNoColor;
    return (COLORREF)wcstoul(s.c_str(), nullptr, 10);
}

struct PlaceTmp { int x = 0, y = 0, w = 0, h = 0, got = 0; };

static void SettingsApplyKey(const std::wstring& k, const std::wstring& v, PlaceTmp& p) {
    auto is = [&](const wchar_t* name) { return lstrcmpiW(k.c_str(), name) == 0; };
    if (is(L"Theme")) g_themeMode = (v == L"1") ? 1 : 0;
    else if (is(L"Language")) g_lang = (v == L"en") ? 1 : 0;
    else if (is(L"TextColor")) g_userText = StrToCol(v);
    else if (is(L"SelectionColor")) g_userSel = StrToCol(v);
    else if (is(L"BorderColor")) g_userBorder = StrToCol(v);
    else if (is(L"LockColumns")) g_lockCols = (v == L"1");
    else if (is(L"ShaderScale")) g_shaderScale = IMax(25, IMin(_wtoi(v.c_str()), 100));
    else if (is(L"ShaderSource")) g_shaderSrc = IMax(0, IMin(_wtoi(v.c_str()), (int)ARRAYSIZE(kShaderSrcNames) - 1));
    else if (is(L"ShaderMode")) g_shaderMode = IMax(0, IMin(_wtoi(v.c_str()), (int)ARRAYSIZE(kShaderModeNames) - 1));
    else if (is(L"CaptureEnabled")) g_capEnabled = (v != L"0");
    else if (is(L"CaptureKey")) { UINT k = (UINT)_wtoi(v.c_str()); if (k) g_capKey = k; }
    else if (is(L"CaptureModifiers")) g_capMods = (UINT)_wtoi(v.c_str());
    else if (is(L"CaptureWithShader")) g_capWithShader = (v != L"0");
    else if (is(L"CaptureFormat")) g_capFormat = IMax(0, IMin(_wtoi(v.c_str()), 2));
    else if (is(L"CaptureResolution")) g_capRes = IMax(0, IMin(_wtoi(v.c_str()), (int)ARRAYSIZE(kShotRes) - 1));
    else if (is(L"EditorKey")) { UINT k = (UINT)_wtoi(v.c_str()); if (k) g_edKey = k; }
    else if (is(L"EditorModifiers")) g_edMods = (UINT)_wtoi(v.c_str());
    else if (is(L"EditorFontName")) g_edFontName = v;
    else if (is(L"EditorFontSize")) g_edFontPt = IMax(0, IMin(_wtoi(v.c_str()), 28));
    else if (is(L"EditorTextColor")) g_edTextClr = StrToCol(v);
    else if (is(L"EditorTableBgColor")) g_edBgClr = StrToCol(v);
    else if (is(L"EditorLineColor")) g_edLineClr = StrToCol(v);
    else if (is(L"EditorPadX")) g_edPadX = IMax(0, IMin(_wtoi(v.c_str()), 40));
    else if (is(L"EditorPadY")) g_edPadY = IMax(0, IMin(_wtoi(v.c_str()), 30));
    else if (is(L"FontName")) g_fontName = v;
    else if (is(L"FontSize")) g_fontPt = IMax(6, IMin(_wtoi(v.c_str()), 28));
    else if (is(L"Column1Width")) g_saved1 = _wtoi(v.c_str());
    else if (is(L"Column2Width")) g_saved2 = _wtoi(v.c_str());
    else if (is(L"WindowX")) { p.x = _wtoi(v.c_str()); p.got |= 1; }
    else if (is(L"WindowY")) { p.y = _wtoi(v.c_str()); p.got |= 2; }
    else if (is(L"WindowWidth")) { p.w = _wtoi(v.c_str()); p.got |= 4; }
    else if (is(L"WindowHeight")) { p.h = _wtoi(v.c_str()); p.got |= 8; }
    else if (is(L"WindowMaximized")) g_wasMax = (v == L"1");
    else if (is(L"DefaultShader")) g_defaultShader = v;
    else if (is(L"ShaderFolder")) g_shaderDir = v;
    else {                                                   // края и столбцы таблиц редактора шейдеров
        for (int t = 0; t < 4; ++t) {
            if (is((L"EditorTableLeft" + std::to_wstring(t)).c_str())) g_edInsL[t] = IMax(0, IMin(_wtoi(v.c_str()), 3000));
            else if (is((L"EditorTableRight" + std::to_wstring(t)).c_str())) g_edInsR[t] = IMax(0, IMin(_wtoi(v.c_str()), 3000));
            else
                for (int c = 0; c < 6; ++c)
                    if (is((L"EditorTableCol" + std::to_wstring(t) + L"_" + std::to_wstring(c)).c_str()))
                        g_edColW[t][c] = IMax(0, IMin(_wtoi(v.c_str()), 4000));
        }
    }
}

static void SettingsFinish(const PlaceTmp& p) {
    g_saved1 = IMax(100, IMin(g_saved1, 2000));
    g_saved2 = IMax(150, IMin(g_saved2, 3000));
    if (p.got == 15 && p.w >= 600 && p.h >= 400) {          // положение окна должно попадать на экран
        RECT r = { p.x, p.y, p.x + p.w, p.y + p.h };
        RECT vs = { GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                    GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                    GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) };
        RECT inter;
        if (IntersectRect(&inter, &r, &vs)) {
            g_placement = r;
            g_hasPlacement = true;
        }
    }
}

static void SettingsSave() {
    if (g_hwnd) {
        WINDOWPLACEMENT wp = {};
        wp.length = sizeof(wp);
        if (GetWindowPlacement(g_hwnd, &wp)) {
            g_placement = wp.rcNormalPosition;
            g_hasPlacement = true;
            g_wasMax = wp.showCmd == SW_SHOWMAXIMIZED;
        }
    }
    std::wstring out = L"; Game Launcher: общие настройки\r\n[Settings]\r\n";
    auto put = [&](const wchar_t* k, const std::wstring& v) {
        out += k;
        out += L'=';
        out += IniEsc(v);
        out += L"\r\n";
    };
    put(L"Language", g_lang.load() == 1 ? L"en" : L"ru");
    put(L"Theme", std::to_wstring(g_themeMode));
    put(L"TextColor", ColToStr(g_userText));
    put(L"SelectionColor", ColToStr(g_userSel));
    put(L"BorderColor", ColToStr(g_userBorder));
    put(L"CaptureEnabled", g_capEnabled ? L"1" : L"0");
    put(L"CaptureKey", std::to_wstring(g_capKey));
    put(L"CaptureModifiers", std::to_wstring(g_capMods));
    put(L"CaptureWithShader", g_capWithShader ? L"1" : L"0");
    put(L"CaptureFormat", std::to_wstring(g_capFormat));
    put(L"CaptureResolution", std::to_wstring(g_capRes));
    put(L"EditorKey", std::to_wstring(g_edKey));
    put(L"EditorModifiers", std::to_wstring(g_edMods));
    put(L"EditorFontName", g_edFontName);
    put(L"EditorFontSize", std::to_wstring(g_edFontPt));
    put(L"EditorTextColor", ColToStr(g_edTextClr));
    put(L"EditorTableBgColor", ColToStr(g_edBgClr));
    put(L"EditorLineColor", ColToStr(g_edLineClr));
    put(L"EditorPadX", std::to_wstring(g_edPadX));
    put(L"EditorPadY", std::to_wstring(g_edPadY));
    for (int t = 0; t < 4; ++t) {
        put((L"EditorTableLeft" + std::to_wstring(t)).c_str(), std::to_wstring(g_edInsL[t]));
        put((L"EditorTableRight" + std::to_wstring(t)).c_str(), std::to_wstring(g_edInsR[t]));
        for (int c = 0; c < 6; ++c)
            put((L"EditorTableCol" + std::to_wstring(t) + L"_" + std::to_wstring(c)).c_str(),
                std::to_wstring(g_edColW[t][c]));
    }
    put(L"FontName", g_fontName);
    put(L"FontSize", std::to_wstring(g_fontPt));
    put(L"LockColumns", g_lockCols ? L"1" : L"0");
    put(L"ShaderScale", std::to_wstring(g_shaderScale));
    put(L"ShaderSource", std::to_wstring(g_shaderSrc));
    put(L"ShaderMode", std::to_wstring(g_shaderMode));
    put(L"Column1Width", std::to_wstring(MulDiv(g_pref1, 96, g_dpi)));     // в единицах 96 DPI
    put(L"Column2Width", std::to_wstring(MulDiv(g_pref2, 96, g_dpi)));
    if (g_hasPlacement) {
        put(L"WindowX", std::to_wstring(g_placement.left));
        put(L"WindowY", std::to_wstring(g_placement.top));
        put(L"WindowWidth", std::to_wstring(g_placement.right - g_placement.left));
        put(L"WindowHeight", std::to_wstring(g_placement.bottom - g_placement.top));
        put(L"WindowMaximized", g_wasMax ? L"1" : L"0");
    }
    put(L"DefaultShader", g_defaultShader);
    put(L"ShaderFolder", g_shaderDir);
    WriteFileAtomic(g_settingsIni, out);
    if (FileExists(g_settingsIni) && FileExists(g_settingsFile)) DeleteFileW(g_settingsFile.c_str());   // старый формат
}

static void SettingsLoad() {
    PlaceTmp pt;
    if (FileExists(g_settingsIni)) {
        auto secs = IniParse(Utf8ToW(ReadAllBytes(g_settingsIni)));
        for (const auto& s : secs)
            if (lstrcmpiW(s.name.c_str(), L"Settings") == 0)
                for (const auto& kv : s.kv) SettingsApplyKey(kv.first, kv.second, pt);
    } else if (FileExists(g_settingsFile)) {                 // старый settings.dat: переносим значения
        static const wchar_t* kMap[][2] = {
            { L"theme", L"Theme" }, { L"textColor", L"TextColor" }, { L"selColor", L"SelectionColor" },
            { L"lockCols", L"LockColumns" }, { L"shaderScale", L"ShaderScale" },
            { L"w1", L"Column1Width" }, { L"w2", L"Column2Width" }, { L"x", L"WindowX" },
            { L"y", L"WindowY" }, { L"w", L"WindowWidth" }, { L"h", L"WindowHeight" },
            { L"max", L"WindowMaximized" }, { L"defShader", L"DefaultShader" },
            { L"shaderDir", L"ShaderFolder" } };
        std::wstring text = Utf8ToW(ReadAllBytes(g_settingsFile));
        size_t pos = 0;
        while (pos < text.size()) {
            size_t e = text.find(L'\n', pos);
            if (e == std::wstring::npos) e = text.size();
            std::wstring line = text.substr(pos, e - pos);
            pos = e + 1;
            if (!line.empty() && line.back() == L'\r') line.pop_back();
            size_t t = line.find(L'\t');
            if (t == std::wstring::npos) continue;
            std::wstring k = line.substr(0, t);
            for (const auto& m : kMap)
                if (k == m[0]) SettingsApplyKey(m[1], Unesc(line.substr(t + 1)), pt);
        }
    }
    SettingsFinish(pt);
}

// ----------------------------------------------------------------------------
//  Прототипы
// ----------------------------------------------------------------------------
static void RefreshCategories(std::wstring selectId);
static void RefreshGames(std::wstring selectId);
static void ShowGame(std::wstring id);
static void LoadShots(int selectIdx);
static void ShowPreview(int sel);
static void FlushDesc();
static void AddGamesFromPaths(const std::vector<std::wstring>& paths);
static void AddShotPaths(const std::vector<std::wstring>& paths);
static void OpenViewer();
static std::wstring ShaderBackendStatus();
static void ChangeFonts();
static void ScreenshotDialog(HWND owner);
static void OpenShaderEditor(HWND gameWnd);
static void OpenPadOptions(bool startWizard);
static void LanguageChanged();

// ----------------------------------------------------------------------------
//  Окно предпросмотра скриншота (кастомный класс)
// ----------------------------------------------------------------------------
static LRESULT CALLBACK PreviewProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        PaintFit(dc, rc, g_previewBmp.get(), g_previewText);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
        SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(ID_PREVIEW, STN_CLICKED), (LPARAM)h);
        return 0;
    case WM_SETCURSOR:
        if (g_previewBmp) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        break;
    case WM_DROPFILES:
        AddShotPaths(DropPaths((HDROP)w));
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ----------------------------------------------------------------------------
//  Просмотр скриншотов в большом окне
// ----------------------------------------------------------------------------
struct ViewerState {
    std::vector<std::wstring> paths;
    int idx = 0;
    std::unique_ptr<Gdiplus::Bitmap> bmp;
};

static void ViewerLoad(HWND h, ViewerState* v) {
    v->bmp = LoadBitmapCopy(v->paths[v->idx]);
    wchar_t t[96];
    swprintf_s(t, TR(L"Скриншот %d из %d   (← → листать, Esc закрыть)"), v->idx + 1, (int)v->paths.size());
    SetWindowTextW(h, t);
    InvalidateRect(h, nullptr, FALSE);
}

static LRESULT CALLBACK ViewerProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    ViewerState* v = (ViewerState*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_NCCREATE:
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        PaintFit(dc, rc, v ? v->bmp.get() : nullptr, TR(L"Не удалось открыть изображение"));
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_KEYDOWN:
        if (v && !v->paths.empty()) {
            int n = (int)v->paths.size();
            if (w == VK_RIGHT || w == VK_SPACE) { v->idx = (v->idx + 1) % n; ViewerLoad(h, v); }
            else if (w == VK_LEFT) { v->idx = (v->idx + n - 1) % n; ViewerLoad(h, v); }
        }
        if (w == VK_ESCAPE) DestroyWindow(h);
        return 0;
    case WM_LBUTTONDOWN:
        if (v && !v->paths.empty()) { v->idx = (v->idx + 1) % (int)v->paths.size(); ViewerLoad(h, v); }
        return 0;
    case WM_NCDESTROY:
        delete v;
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

static void OpenViewer() {
    Game* g = FindGame(g_curGameId);
    if (!g || g->shots.empty()) return;
    ViewerState* v = new ViewerState();
    for (const auto& rel : g->shots) v->paths.push_back(ShotPath(rel));
    int sel = ListView_GetNextItem(g_thumbs, -1, LVNI_SELECTED);
    v->idx = sel < 0 ? 0 : sel;
    HWND h = CreateWindowExW(0, L"GLViewer", TR(L"Скриншот"), WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, S(1100), S(720),
                             g_hwnd, nullptr, g_hInst, v);
    if (!h) return;
    ViewerLoad(h, v);
    ShowWindow(h, SW_SHOW);
    SetFocus(h);
}

// ----------------------------------------------------------------------------
//  Модальные диалоги (ввод текста и добавление/редактирование игры)
// ----------------------------------------------------------------------------
struct GameForm {
    std::wstring name, path, args, category;
    bool useShader = false;                   // применять шейдер RetroArch (оверлей)
    std::wstring shader;                      // пресет .slangp
    bool ownSrc = false;                      // у игры свой «источник для шейдера»
    int srcMode = 0;
};

struct DlgState {
    int kind = 0;                             // 0 = ввод текста, 1 = игра, 2 = настройки
    HWND hwnd = nullptr;
    bool done = false, ok = false;
    std::wstring title, prompt, text;         // для ввода текста
    GameForm init, result;                    // для игры
    std::wstring defCat;
    bool useShader = false;
    int sTheme = 0;                           // для настроек
    int sLang = 0;                            // язык интерфейса: 0 = русский, 1 = English
    COLORREF sText = kNoColor, sSel = kNoColor;
    bool sLock = false;
    int sScale = 100;
    COLORREF sBorder = kNoColor;
    std::wstring sFont;
    int sFontPt = 9;
    HWND cFont = nullptr, cSize = nullptr, cSrc = nullptr, cMode = nullptr;
    int sSrc = 0, sMode = 0;
    bool ownSrc = false;                                       // диалог игры: свой источник для шейдера
    bool openEditor = false;                                   // после «ОК» открыть редактор шейдеров
    bool openPad = false;                                      // после «ОК» открыть «Опции геймпада»
    bool cEnable = true, cShader = true, waitKey = false;      // скриншоты
    UINT cKey = VK_SNAPSHOT, cMods = 0;
    int cFmt = 0, cRes = 0;
    std::wstring sDefShader, sShDir;
    HWND e1 = nullptr, e2 = nullptr, e3 = nullptr, e4 = nullptr, e5 = nullptr, combo = nullptr;
    HWND bBrowse2 = nullptr, bBrowse3 = nullptr;
};

static HWND Mk(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style, int id,
               DWORD ex = 0, int x = 0, int y = 0, int w = 10, int h = 10) {
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                             parent, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static std::wstring ToggleText(bool on, const wchar_t* label) {
    return std::wstring(on ? L"\u2611  " : L"\u2610  ") + label;
}

static std::wstring RadioText(bool on, const wchar_t* label) {
    return std::wstring(on ? L"\u25CF  " : L"\u25CB  ") + label;
}

static std::wstring ScaleText(int pct) {
    return TR(L"Масштаб вывода шейдера: ") + std::to_wstring(pct) + TR(L"%  (меньше = быстрее, клик меняет)");
}

static bool BrowseFile(HWND owner, const wchar_t* filter, const wchar_t* title,
                       const std::wstring& startDir, std::wstring& out) {
    OPENFILENAMEW ofn = {};
    wchar_t file[MAX_PATH * 2] = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = file;
    ofn.nMaxFile = ARRAYSIZE(file);
    ofn.lpstrTitle = title;
    ofn.lpstrInitialDir = startDir.empty() ? nullptr : startDir.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                OFN_NODEREFERENCELINKS | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return false;
    out = file;
    return true;
}

static bool PickFolder(HWND owner, const wchar_t* title, std::wstring& out) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t path[MAX_PATH] = {};
    bool ok = SHGetPathFromIDListW(pidl, path) != FALSE;
    CoTaskMemFree(pidl);
    if (ok) out = path;
    return ok;
}

static bool PickColor(HWND owner, COLORREF& c) {
    static COLORREF custom[16] = {};
    CHOOSECOLORW cc = {};
    cc.lStructSize = sizeof(cc);
    cc.hwndOwner = owner;
    cc.rgbResult = c;
    cc.lpCustColors = custom;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&cc)) return false;
    c = cc.rgbResult;
    return true;
}

static void UpdateShaderEnable(DlgState* st) {
    EnableWindow(st->e4, st->useShader);
    EnableWindow(st->bBrowse2, st->useShader);
    EnableWindow(GetDlgItem(st->hwnd, ID_D_OWNSRC), st->useShader);
    EnableWindow(st->cSrc, st->useShader && st->ownSrc);
}

static std::wstring KeyNameText(UINT vk, UINT mods) {
    std::wstring s;
    if (mods & MOD_CONTROL) s += L"Ctrl+";
    if (mods & MOD_ALT) s += L"Alt+";
    if (mods & MOD_SHIFT) s += L"Shift+";
    switch (vk) {
    case VK_SNAPSHOT: return s + L"Print Screen";
    case VK_PAUSE:    return s + L"Pause";
    case VK_SCROLL:   return s + L"Scroll Lock";
    case VK_INSERT:   return s + L"Insert";
    case VK_DELETE:   return s + L"Delete";
    case VK_HOME:     return s + L"Home";
    case VK_END:      return s + L"End";
    case VK_PRIOR:    return s + L"Page Up";
    case VK_NEXT:     return s + L"Page Down";
    case VK_LEFT:     return s + L"\u2190";
    case VK_RIGHT:    return s + L"\u2192";
    case VK_UP:       return s + L"\u2191";
    case VK_DOWN:     return s + L"\u2193";
    }
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t buf[64] = {};
    if (sc && GetKeyNameTextW((LONG)(sc << 16), buf, 64) > 0) return s + buf;
    wchar_t t[32];
    swprintf_s(t, TR(L"код 0x%02X"), vk);
    return s + t;
}

static std::wstring KeyBtnText(UINT vk, UINT mods) {
    return TR(L"Клавиша: ") + KeyNameText(vk, mods) + TR(L"     (нажмите, чтобы изменить)");
}

static const int kFontSizes[] = { 8, 9, 10, 11, 12, 13, 14, 16, 18 };

static int CALLBACK FontEnumProc(const LOGFONTW* lf, const TEXTMETRICW*, DWORD type, LPARAM lp) {
    if (lf->lfFaceName[0] == L'@' || (type & RASTER_FONTTYPE)) return 1;       // без вертикальных и растровых
    ((std::vector<std::wstring>*)lp)->push_back(lf->lfFaceName);
    return 1;
}

// шрифты Windows, которые умеют русский алфавит (иначе текст интерфейса превратится в квадратики)
static std::vector<std::wstring> ListFonts() {
    std::vector<std::wstring> v;
    LOGFONTW lf = {};
    lf.lfCharSet = RUSSIAN_CHARSET;
    HDC dc = GetDC(nullptr);
    EnumFontFamiliesExW(dc, &lf, FontEnumProc, (LPARAM)&v, 0);
    ReleaseDC(nullptr, dc);
    auto less = [](const std::wstring& a, const std::wstring& b) { return lstrcmpiW(a.c_str(), b.c_str()) < 0; };
    std::sort(v.begin(), v.end(), less);
    v.erase(std::unique(v.begin(), v.end(), [](const std::wstring& a, const std::wstring& b) {
                return lstrcmpiW(a.c_str(), b.c_str()) == 0; }), v.end());
    return v;
}

static LRESULT CALLBACK DlgProc(HWND hwnd, UINT m, WPARAM w, LPARAM l) {
    DlgState* st = (DlgState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (m) {
    case WM_NCCREATE:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)l)->lpCreateParams);
        break;

    case WM_CREATE: {
        st = (DlgState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        st->hwnd = hwnd;
        RECT rc;
        GetClientRect(hwnd, &rc);
        int CW = rc.right, CH = rc.bottom;
        const DWORD EDX = 0;                               // рамки рисуются в WM_PAINT цветом темы
        const DWORD BTN = BS_OWNERDRAW | WS_TABSTOP;
        int lx = FS(14), lw = FS(110), ex = FS(130), ew = CW - FS(130) - FS(14), eh = FS(24), bw = FS(80);

        if (st->kind == 0) {
            Mk(hwnd, L"STATIC", st->prompt.c_str(), SS_LEFT, 0, 0, FS(14), FS(14), CW - FS(28), FS(20));
            st->e1 = Mk(hwnd, L"EDIT", st->text.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ID_D_EDIT1, EDX,
                        FS(14), FS(38), CW - FS(28), FS(24));
        } else if (st->kind == 1) {
            int r0 = FS(16), r1 = FS(52), r2 = FS(88), r3 = FS(124), r4 = FS(164), r5 = FS(202), r6 = FS(238);
            Mk(hwnd, L"STATIC", TR(L"Название:"), SS_LEFT, 0, 0, lx, r0 + FS(3), lw, FS(20));
            Mk(hwnd, L"STATIC", TR(L"Ярлык / файл:"), SS_LEFT, 0, 0, lx, r1 + FS(3), lw, FS(20));
            Mk(hwnd, L"STATIC", TR(L"Аргументы:"), SS_LEFT, 0, 0, lx, r2 + FS(3), lw, FS(20));
            Mk(hwnd, L"STATIC", TR(L"Категория:"), SS_LEFT, 0, 0, lx, r3 + FS(3), lw, FS(20));
            st->e1 = Mk(hwnd, L"EDIT", st->init.name.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ID_D_EDIT1, EDX,
                        ex, r0, ew, eh);
            st->e2 = Mk(hwnd, L"EDIT", st->init.path.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ID_D_EDIT2, EDX,
                        ex, r1, ew - FS(88), eh);
            Mk(hwnd, L"BUTTON", TR(L"Обзор…"), BTN, ID_D_BROWSE, 0, CW - FS(14) - bw, r1 - FS(1), bw, eh + FS(2));
            st->e3 = Mk(hwnd, L"EDIT", st->init.args.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ID_D_EDIT3, EDX,
                        ex, r2, ew, eh);
            st->combo = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_D_COMBO, 0,
                           ex, r3, ew, FS(220));
            SendMessageW(st->combo, CB_ADDSTRING, 0, (LPARAM)TR(L"(без категории)"));
            int sel = 0;
            for (size_t i = 0; i < g_cats.size(); ++i) {
                SendMessageW(st->combo, CB_ADDSTRING, 0, (LPARAM)g_cats[i].c_str());
                if (g_cats[i] == st->init.category) sel = (int)i + 1;
            }
            SendMessageW(st->combo, CB_SETCURSEL, sel, 0);

            // --- шейдер RetroArch ---
            st->useShader = st->init.useShader;
            Mk(hwnd, L"BUTTON",
               ToggleText(st->useShader, TR(L"Применять шейдер RetroArch (оверлей поверх окна игры)")).c_str(),
               BTN, ID_D_SHADER, 0, lx, r4, CW - 2 * lx, FS(28));
            Mk(hwnd, L"STATIC", TR(L"Пресет (.slangp):"), SS_LEFT, 0, 0, lx, r5 + FS(3), lw, FS(20));
            st->e4 = Mk(hwnd, L"EDIT", st->init.shader.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ID_D_EDIT4, EDX,
                        ex, r5, ew - FS(88), eh);
            st->bBrowse2 = Mk(hwnd, L"BUTTON", TR(L"Обзор…"), BTN, ID_D_BROWSE2, 0,
                              CW - FS(14) - bw, r5 - FS(1), bw, eh + FS(2));
            // свой «источник для шейдера» для этой игры (у каждой игры своё разрешение)
            st->ownSrc = st->init.ownSrc;
            Mk(hwnd, L"BUTTON",
               ToggleText(st->ownSrc, TR(L"Свой источник для шейдера у этой игры (вместо общего из «Настроек»)")).c_str(),
               BTN, ID_D_OWNSRC, 0, lx, r6, CW - 2 * lx, FS(28));
            st->cSrc = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_D_SRC, 0,
                          lx, FS(274), CW - 2 * lx, FS(300));
            for (int i = 0; i < (int)ARRAYSIZE(kShaderSrcNames); ++i)
                SendMessageW(st->cSrc, CB_ADDSTRING, 0, (LPARAM)TR(kShaderSrcNames[i]));
            SendMessageW(st->cSrc, CB_SETCURSEL,
                         st->ownSrc ? IMax(0, IMin(st->init.srcMode, (int)ARRAYSIZE(kShaderSrcNames) - 1))
                                    : g_shaderSrc, 0);
            Mk(hwnd, L"STATIC",
               TR(L"Работает в окне, «окне без рамки» и в «полноэкранном» режиме, который Windows показывает как безрамочное окно "
               L"(большинство современных игр). Настоящий эксклюзивный полноэкранный режим не поддерживается. Шейдер можно включать и "
               L"выключать для текущего окна клавишами Ctrl+Alt+S. Если поле пустое, берётся пресет "
               L"по умолчанию из «Настроек»."),
               SS_LEFT, ID_HINT, 0, lx, FS(316), CW - 2 * lx, FS(56));
            UpdateShaderEnable(st);
        } else if (st->kind == 3) {                                  // скриншоты из игры
            int y0 = FS(16), y1 = FS(56), y2 = FS(96), y3 = FS(140), y4 = FS(184), y5 = FS(228);
            int bh = FS(28);
            Mk(hwnd, L"BUTTON", ToggleText(st->cEnable, TR(L"Снимать скриншоты из игры по клавише")).c_str(),
               BTN, ID_C_ENABLE, 0, lx, y0, CW - 2 * lx, bh);
            Mk(hwnd, L"STATIC", TR(L"Клавиша:"), SS_LEFT, 0, 0, lx, y1 + FS(5), lw, FS(20));
            Mk(hwnd, L"BUTTON", KeyBtnText(st->cKey, st->cMods).c_str(), BTN, ID_C_KEY, 0, ex, y1, ew, bh);
            Mk(hwnd, L"BUTTON", ToggleText(st->cShader, TR(L"Снимать с шейдером (если он включён для игры)")).c_str(),
               BTN, ID_C_SHADER, 0, lx, y2, CW - 2 * lx, bh);
            Mk(hwnd, L"STATIC", TR(L"Формат:"), SS_LEFT, 0, 0, lx, y3 + FS(5), lw, FS(20));
            int fw = (ew - 2 * FS(6)) / 3;
            Mk(hwnd, L"BUTTON", RadioText(st->cFmt == 0, L"PNG").c_str(), BTN, ID_C_PNG, 0, ex, y3, fw, bh);
            Mk(hwnd, L"BUTTON", RadioText(st->cFmt == 1, L"JPEG").c_str(), BTN, ID_C_JPG, 0,
               ex + fw + FS(6), y3, fw, bh);
            Mk(hwnd, L"BUTTON", RadioText(st->cFmt == 2, L"WebP").c_str(), BTN, ID_C_WEBP, 0,
               ex + 2 * (fw + FS(6)), y3, fw, bh);
            Mk(hwnd, L"STATIC", TR(L"Разрешение:"), SS_LEFT, 0, 0, lx, y4 + FS(5), lw, FS(20));
            st->combo = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_C_RES, 0,
                           ex, y4, ew, FS(260));
            for (int i = 0; i < (int)ARRAYSIZE(kShotResNames); ++i)
                SendMessageW(st->combo, CB_ADDSTRING, 0, (LPARAM)TR(kShotResNames[i]));
            SendMessageW(st->combo, CB_SETCURSEL, st->cRes, 0);
            Mk(hwnd, L"STATIC",
               TR(L"Клавиша работает, пока активно окно игры, запущенной из лаунчера (в других программах "
               L"Print Screen не перехватывается). Для игр на Direct3D 11 кадр снимает хук внутри игры - это работает и в "
               L"эксклюзивном полноэкранном режиме (нужен GameHook64.dll / GameHook32.dll); для остальных игр - окно или «окно без рамки». "
               L"Скриншот вписывается в выбранное разрешение с сохранением пропорций. JPEG и WebP сохраняются "
               L"с качеством 90%. Для WebP нужен кодек «Расширения для изображений WebP» (в Windows 11 он есть)."),
               SS_LEFT, ID_HINT, 0, lx, y5, CW - 2 * lx, FS(110));
        } else {                                                    // настройки
            int yL = FS(16), y0 = FS(56), y1 = FS(96), y2 = FS(136), y3 = FS(180), ySrc = FS(248), yMode = FS(280), y4 = FS(316), y5 = FS(344), y6 = FS(378);
            int bwid = FS(150), bh = FS(28);
            Mk(hwnd, L"STATIC", TR(L"Язык:"), SS_LEFT, 0, 0, lx, yL + FS(5), lw, FS(20));
            Mk(hwnd, L"BUTTON", RadioText(st->sLang == 0, L"Русский").c_str(), BTN, ID_S_LANG_RU, 0,
               ex, yL, bwid, bh);
            Mk(hwnd, L"BUTTON", RadioText(st->sLang == 1, L"English").c_str(), BTN, ID_S_LANG_EN, 0,
               ex + bwid + FS(8), yL, bwid, bh);
            Mk(hwnd, L"STATIC", TR(L"Тема:"), SS_LEFT, 0, 0, lx, y0 + FS(5), lw, FS(20));
            Mk(hwnd, L"BUTTON", RadioText(st->sTheme == 0, TR(L"Тёмная")).c_str(), BTN, ID_S_DARK, 0,
               ex, y0, bwid, bh);
            Mk(hwnd, L"BUTTON", RadioText(st->sTheme == 1, TR(L"Светлая")).c_str(), BTN, ID_S_LIGHT, 0,
               ex + bwid + FS(8), y0, bwid, bh);

            // цвета: текст / выделение / рамки / сброс
            int cb = (CW - ex - FS(14) - 3 * FS(6)) / 4;
            Mk(hwnd, L"STATIC", TR(L"Цвета:"), SS_LEFT, 0, 0, lx, y1 + FS(5), lw, FS(20));
            Mk(hwnd, L"BUTTON", TR(L"Текст…"), BTN, ID_S_TEXTCOL, 0, ex, y1, cb, bh);
            Mk(hwnd, L"BUTTON", TR(L"Выделение…"), BTN, ID_S_SELCOL, 0, ex + (cb + FS(6)), y1, cb, bh);
            Mk(hwnd, L"BUTTON", TR(L"Рамки…"), BTN, ID_S_BORDERCOL, 0, ex + 2 * (cb + FS(6)), y1, cb, bh);
            Mk(hwnd, L"BUTTON", TR(L"Сбросить"), BTN, ID_S_RESET, 0, ex + 3 * (cb + FS(6)), y1, cb, bh);

            // шрифт и его размер
            Mk(hwnd, L"STATIC", TR(L"Шрифт:"), SS_LEFT, 0, 0, lx, y2 + FS(5), lw, FS(20));
            st->cFont = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_S_FONT, 0,
                           ex, y2, ew - FS(96), FS(260));
            st->cSize = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_S_FONTSIZE, 0,
                           CW - FS(14) - FS(86), y2, FS(86), FS(260));
            std::vector<std::wstring> fonts = ListFonts();
            int fsel = -1;
            for (size_t i = 0; i < fonts.size(); ++i) {
                SendMessageW(st->cFont, CB_ADDSTRING, 0, (LPARAM)fonts[i].c_str());
                if (lstrcmpiW(fonts[i].c_str(), st->sFont.c_str()) == 0) fsel = (int)i;
            }
            if (fsel < 0) {                                  // текущего шрифта нет в списке - добавим сверху
                SendMessageW(st->cFont, CB_INSERTSTRING, 0, (LPARAM)st->sFont.c_str());
                fsel = 0;
            }
            SendMessageW(st->cFont, CB_SETCURSEL, fsel, 0);
            int ssel = 0, bestDiff = 1000;
            for (int i = 0; i < (int)ARRAYSIZE(kFontSizes); ++i) {
                wchar_t sz[8];
                swprintf_s(sz, L"%d", kFontSizes[i]);
                SendMessageW(st->cSize, CB_ADDSTRING, 0, (LPARAM)sz);
                int diff = abs(kFontSizes[i] - st->sFontPt);
                if (diff < bestDiff) { bestDiff = diff; ssel = i; }
            }
            SendMessageW(st->cSize, CB_SETCURSEL, ssel, 0);

            Mk(hwnd, L"BUTTON",
               ToggleText(st->sLock, TR(L"Закрепить колонки (запретить перетаскивание границ)")).c_str(),
               BTN, ID_S_LOCK, 0, lx, y3, CW - 2 * lx, bh);
            Mk(hwnd, L"BUTTON", ScaleText(st->sScale).c_str(), BTN, ID_S_SCALE, 0,
               lx, y3 + FS(34), CW - 2 * lx, bh);
            st->cSrc = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_S_SRC, 0,
                          lx, ySrc, CW - 2 * lx, FS(300));
            for (int i = 0; i < (int)ARRAYSIZE(kShaderSrcNames); ++i)
                SendMessageW(st->cSrc, CB_ADDSTRING, 0, (LPARAM)TR(kShaderSrcNames[i]));
            SendMessageW(st->cSrc, CB_SETCURSEL, st->sSrc, 0);
            st->cMode = Mk(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_S_MODE, 0,
                           lx, yMode, CW - 2 * lx, FS(200));
            for (int i = 0; i < (int)ARRAYSIZE(kShaderModeNames); ++i)
                SendMessageW(st->cMode, CB_ADDSTRING, 0, (LPARAM)TR(kShaderModeNames[i]));
            SendMessageW(st->cMode, CB_SETCURSEL, st->sMode, 0);

            HWND hdr = Mk(hwnd, L"STATIC", TR(L"Шейдеры RetroArch"), SS_LEFT | SS_NOPREFIX, ID_HDR, 0,
                          lx, y4, CW - 2 * lx, FS(22));
            SendMessageW(hdr, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
            Mk(hwnd, L"STATIC", TR(L"Пресет по умолчанию:"), SS_LEFT, 0, 0, lx, y5 + FS(3), lw, FS(20));
            st->e1 = Mk(hwnd, L"EDIT", st->sDefShader.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ID_S_DEFSH, EDX,
                        ex, y5, ew - FS(88), eh);
            Mk(hwnd, L"BUTTON", TR(L"Обзор…"), BTN, ID_S_DEFSHBR, 0, CW - FS(14) - bw, y5 - FS(1), bw, eh + FS(2));
            Mk(hwnd, L"STATIC", TR(L"Папка шейдеров:"), SS_LEFT, 0, 0, lx, y6 + FS(3), lw, FS(20));
            st->e2 = Mk(hwnd, L"EDIT", st->sShDir.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, ID_S_SHDIR, EDX,
                        ex, y6, ew - FS(88), eh);
            Mk(hwnd, L"BUTTON", TR(L"Обзор…"), BTN, ID_S_SHBROWSE, 0, CW - FS(14) - bw, y6 - FS(1), bw, eh + FS(2));
            Mk(hwnd, L"STATIC", ShaderBackendStatus().c_str(),
               SS_LEFT, ID_HINT, 0, lx, y6 + FS(30), CW - 2 * lx, FS(64));
        }

        int by = CH - FS(42), bwd = FS(100), bht = FS(28);
        Mk(hwnd, L"BUTTON", L"OK", BTN, IDOK, 0, CW - FS(14) - bwd * 2 - FS(8), by, bwd, bht);
        Mk(hwnd, L"BUTTON", TR(L"Отмена"), BTN, IDCANCEL, 0, CW - FS(14) - bwd, by, bwd, bht);
        if (st->kind == 2) {
            Mk(hwnd, L"BUTTON", TR(L"Скриншоты…"), BTN, ID_S_SHOTS, 0, FS(14), by, FS(160), bht);
            Mk(hwnd, L"BUTTON", TR(L"Редактор шейдеров…"), BTN, ID_S_EDITOR, 0, FS(14) + FS(160) + FS(8), by, FS(150), bht);
            Mk(hwnd, L"BUTTON", TR(L"Опции геймпада…"), BTN, ID_S_PAD, 0, FS(14), by - FS(38), FS(318), bht);
        }

        HWND edits[] = { st->e1, st->e2, st->e3, st->e4, st->e5, st->combo, st->cFont, st->cSize, st->cSrc, st->cMode };
        for (HWND e : edits)
            if (e) ThemeCtl(e, L"DarkMode_CFD", nullptr);
        return 0;
    }

    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)w, &rc, g_brBg);
        return 1;
    }

    case WM_ACTIVATE:                                      // подсветка фокуса только у активного окна
        InvalidateRect(hwnd, nullptr, FALSE);
        break;

    case WM_PAINT: {                                       // рамки вокруг полей ввода и выпадающих списков цветом темы
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        for (HWND c = GetWindow(hwnd, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
            wchar_t cls[16] = {};
            GetClassNameW(c, cls, 16);
            if ((lstrcmpiW(cls, L"Edit") == 0 || lstrcmpiW(cls, L"ComboBox") == 0) && IsWindowVisible(c))
                FrameChild(hwnd, c, dc);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return OnCtlColor(m, (HDC)w, (HWND)l);

    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)l;
        if (d->CtlType != ODT_BUTTON || !st) break;
        COLORREF face = kNoColor;
        bool left = false;
        switch (d->CtlID) {
        case ID_S_TEXTCOL: face = st->sText != kNoColor ? st->sText : DefaultText(st->sTheme); break;
        case ID_S_SELCOL:  face = st->sSel != kNoColor ? st->sSel : DefaultSel(st->sTheme); break;
        case ID_S_BORDERCOL: face = st->sBorder != kNoColor ? st->sBorder : DefaultBorder(st->sTheme); break;
        case ID_D_SHADER: case ID_S_LOCK: case ID_S_DARK: case ID_S_LIGHT: case ID_S_LANG_RU: case ID_S_LANG_EN: case ID_C_ENABLE: case ID_C_SHADER: case ID_D_OWNSRC: left = true; break;
        }
        DrawThemedButton(d, face, left);
        return TRUE;
    }

    case WM_COMMAND:
        if (!st) break;
        {
            UINT nc = HIWORD(w);                           // фокус пришёл/ушёл: перерисовать рамки
            if (nc == CBN_SETFOCUS || nc == CBN_KILLFOCUS || nc == EN_SETFOCUS || nc == EN_KILLFOCUS)
                InvalidateRect(hwnd, nullptr, FALSE);
        }
        switch (LOWORD(w)) {
        // ---------- диалог игры ----------
        case ID_D_BROWSE: {
            std::wstring out;
            if (BrowseFile(hwnd, kFilterGames, TR(L"Выберите ярлык, программу или ROM"),
                           FileDir(Trim(GetText(st->e2))), out)) {
                SetWindowTextW(st->e2, out.c_str());
                if (Trim(GetText(st->e1)).empty()) SetWindowTextW(st->e1, FileStem(out).c_str());
            }
            return 0;
        }
        case ID_D_SHADER:
            st->useShader = !st->useShader;
            SetWindowTextW(GetDlgItem(hwnd, ID_D_SHADER),
                           ToggleText(st->useShader, TR(L"Применять шейдер RetroArch (оверлей поверх окна игры)")).c_str());
            UpdateShaderEnable(st);
            return 0;
        case ID_D_OWNSRC:
            st->ownSrc = !st->ownSrc;
            SetWindowTextW(GetDlgItem(hwnd, ID_D_OWNSRC),
                           ToggleText(st->ownSrc, TR(L"Свой источник для шейдера у этой игры (вместо общего из «Настроек»)")).c_str());
            UpdateShaderEnable(st);
            return 0;
        case ID_D_BROWSE2: {
            std::wstring out, start = FileDir(Trim(GetText(st->e4)));
            if (start.empty()) start = g_shaderDir;
            if (BrowseFile(hwnd, kFilterShaders, TR(L"Выберите пресет шейдера RetroArch (.slangp)"), start, out))
                SetWindowTextW(st->e4, out.c_str());
            return 0;
        }

        // ---------- настройки ----------
        case ID_S_LANG_RU:
        case ID_S_LANG_EN:                                   // язык применится по «ОК»
            st->sLang = (LOWORD(w) == ID_S_LANG_RU) ? 0 : 1;
            SetWindowTextW(GetDlgItem(hwnd, ID_S_LANG_RU), RadioText(st->sLang == 0, L"Русский").c_str());
            SetWindowTextW(GetDlgItem(hwnd, ID_S_LANG_EN), RadioText(st->sLang == 1, L"English").c_str());
            return 0;
        case ID_S_DARK:
        case ID_S_LIGHT:
            st->sTheme = (LOWORD(w) == ID_S_DARK) ? 0 : 1;
            SetWindowTextW(GetDlgItem(hwnd, ID_S_DARK), RadioText(st->sTheme == 0, TR(L"Тёмная")).c_str());
            SetWindowTextW(GetDlgItem(hwnd, ID_S_LIGHT), RadioText(st->sTheme == 1, TR(L"Светлая")).c_str());
            InvalidateRect(GetDlgItem(hwnd, ID_S_TEXTCOL), nullptr, TRUE);
            InvalidateRect(GetDlgItem(hwnd, ID_S_SELCOL), nullptr, TRUE);
            InvalidateRect(GetDlgItem(hwnd, ID_S_BORDERCOL), nullptr, TRUE);
            return 0;
        case ID_S_TEXTCOL: {
            COLORREF c = st->sText != kNoColor ? st->sText : DefaultText(st->sTheme);
            if (PickColor(hwnd, c)) {
                st->sText = c;
                InvalidateRect(GetDlgItem(hwnd, ID_S_TEXTCOL), nullptr, TRUE);
            }
            return 0;
        }
        case ID_S_SELCOL: {
            COLORREF c = st->sSel != kNoColor ? st->sSel : DefaultSel(st->sTheme);
            if (PickColor(hwnd, c)) {
                st->sSel = c;
                InvalidateRect(GetDlgItem(hwnd, ID_S_SELCOL), nullptr, TRUE);
            }
            return 0;
        }
        case ID_S_BORDERCOL: {
            COLORREF c = st->sBorder != kNoColor ? st->sBorder : DefaultBorder(st->sTheme);
            if (PickColor(hwnd, c)) {
                st->sBorder = c;
                InvalidateRect(GetDlgItem(hwnd, ID_S_BORDERCOL), nullptr, TRUE);
            }
            return 0;
        }
        case ID_S_RESET:
            st->sText = kNoColor;
            st->sSel = kNoColor;
            st->sBorder = kNoColor;
            InvalidateRect(GetDlgItem(hwnd, ID_S_TEXTCOL), nullptr, TRUE);
            InvalidateRect(GetDlgItem(hwnd, ID_S_SELCOL), nullptr, TRUE);
            InvalidateRect(GetDlgItem(hwnd, ID_S_BORDERCOL), nullptr, TRUE);
            return 0;
        case ID_S_LOCK:
            st->sLock = !st->sLock;
            SetWindowTextW(GetDlgItem(hwnd, ID_S_LOCK),
                           ToggleText(st->sLock, TR(L"Закрепить колонки (запретить перетаскивание границ)")).c_str());
            return 0;
        case ID_S_SCALE:
            st->sScale = st->sScale == 100 ? 75 : (st->sScale == 75 ? 50 : 100);
            SetWindowTextW(GetDlgItem(hwnd, ID_S_SCALE), ScaleText(st->sScale).c_str());
            return 0;
        case ID_S_DEFSHBR: {
            std::wstring out, start = FileDir(Trim(GetText(st->e1)));
            if (start.empty()) start = g_shaderDir;
            if (BrowseFile(hwnd, kFilterShaders, TR(L"Выберите пресет шейдера по умолчанию (.slangp)"), start, out))
                SetWindowTextW(st->e1, out.c_str());
            return 0;
        }
        case ID_S_SHBROWSE: {
            std::wstring out;
            if (PickFolder(hwnd, TR(L"Папка с шейдерами RetroArch"), out)) SetWindowTextW(st->e2, out.c_str());
            return 0;
        }

        // ---------- скриншоты ----------
        case ID_S_SHOTS:
            ScreenshotDialog(hwnd);
            return 0;
        case ID_S_EDITOR:                                    // сохранить настройки и открыть редактор шейдеров
            st->openEditor = true;
            SendMessageW(hwnd, WM_COMMAND, IDOK, 0);
            return 0;
        case ID_S_PAD:                                       // сохранить настройки и открыть «Опции геймпада»
            st->openPad = true;
            SendMessageW(hwnd, WM_COMMAND, IDOK, 0);
            return 0;
        case ID_C_ENABLE:
            st->cEnable = !st->cEnable;
            SetWindowTextW(GetDlgItem(hwnd, ID_C_ENABLE),
                           ToggleText(st->cEnable, TR(L"Снимать скриншоты из игры по клавише")).c_str());
            return 0;
        case ID_C_SHADER:
            st->cShader = !st->cShader;
            SetWindowTextW(GetDlgItem(hwnd, ID_C_SHADER),
                           ToggleText(st->cShader, TR(L"Снимать с шейдером (если он включён для игры)")).c_str());
            return 0;
        case ID_C_PNG:
        case ID_C_JPG:
        case ID_C_WEBP:
            st->cFmt = LOWORD(w) == ID_C_PNG ? 0 : (LOWORD(w) == ID_C_JPG ? 1 : 2);
            SetWindowTextW(GetDlgItem(hwnd, ID_C_PNG), RadioText(st->cFmt == 0, L"PNG").c_str());
            SetWindowTextW(GetDlgItem(hwnd, ID_C_JPG), RadioText(st->cFmt == 1, L"JPEG").c_str());
            SetWindowTextW(GetDlgItem(hwnd, ID_C_WEBP), RadioText(st->cFmt == 2, L"WebP").c_str());
            return 0;
        case ID_C_KEY:
            st->waitKey = true;
            SetWindowTextW(GetDlgItem(hwnd, ID_C_KEY), TR(L"Нажмите клавишу или сочетание\u2026   (Esc \u2014 отмена)"));
            SetFocus(hwnd);
            return 0;

        // ---------- общие кнопки ----------
        case IDOK:
            if (st->kind == 0) {
                st->text = Trim(GetText(st->e1));
            } else if (st->kind == 1) {
                GameForm f;
                f.name = Trim(GetText(st->e1));
                f.path = Trim(GetText(st->e2));
                f.args = Trim(GetText(st->e3));
                int ci = (int)SendMessageW(st->combo, CB_GETCURSEL, 0, 0);
                f.category = (ci > 0 && ci - 1 < (int)g_cats.size()) ? g_cats[ci - 1] : L"";
                f.useShader = st->useShader;
                f.shader = Trim(GetText(st->e4));
                f.ownSrc = st->ownSrc;
                int gsrc = (int)SendMessageW(st->cSrc, CB_GETCURSEL, 0, 0);
                f.srcMode = gsrc >= 0 ? gsrc : 0;
                if (f.name.empty()) {
                    MessageBoxW(hwnd, TR(L"Введите название игры."), kAppTitle, MB_ICONWARNING);
                    return 0;
                }
                if (f.path.empty() || GetFileAttributesW(f.path.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    MessageBoxW(hwnd, TR(L"Файл по указанному пути не найден."), kAppTitle, MB_ICONWARNING);
                    return 0;
                }
                if (f.useShader && f.shader.empty() && g_defaultShader.empty()) {
                    MessageBoxW(hwnd, TR(L"Выберите пресет шейдера (.slangp) или задайте пресет по умолчанию в «Настройках»."),
                                kAppTitle, MB_ICONWARNING);
                    return 0;
                }
                st->result = f;
            } else if (st->kind == 3) {
                st->cRes = (int)SendMessageW(st->combo, CB_GETCURSEL, 0, 0);
                if (st->cRes < 0) st->cRes = 0;
            } else {
                st->sDefShader = Trim(GetText(st->e1));
                st->sShDir = Trim(GetText(st->e2));
                int srci = (int)SendMessageW(st->cSrc, CB_GETCURSEL, 0, 0);
                if (srci >= 0) st->sSrc = srci;
                int modei = (int)SendMessageW(st->cMode, CB_GETCURSEL, 0, 0);
                if (modei >= 0) st->sMode = modei;
                int fi = (int)SendMessageW(st->cFont, CB_GETCURSEL, 0, 0);
                if (fi >= 0) {
                    int n = (int)SendMessageW(st->cFont, CB_GETLBTEXTLEN, fi, 0);
                    if (n > 0) {
                        std::wstring t(n, L'\0');
                        SendMessageW(st->cFont, CB_GETLBTEXT, fi, (LPARAM)&t[0]);
                        st->sFont = t;
                    }
                }
                int si = (int)SendMessageW(st->cSize, CB_GETCURSEL, 0, 0);
                if (si >= 0 && si < (int)ARRAYSIZE(kFontSizes)) st->sFontPt = kFontSizes[si];
            }
            st->ok = true;
            st->done = true;
            return 0;
        case IDCANCEL:
            st->done = true;
            return 0;
        }
        break;

    case WM_CLOSE:
        if (st) st->done = true;
        return 0;
    }
    return DefWindowProcW(hwnd, m, w, l);
}

static bool RunModal(DlgState& st, int cw, int ch, HWND owner = nullptr) {
    if (!owner) owner = g_hwnd;
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    DWORD ex = WS_EX_DLGMODALFRAME;
    RECT r = { 0, 0, cw, ch };
    AdjustWindowRectEx(&r, style, FALSE, ex);
    int W = r.right - r.left, H = r.bottom - r.top;

    RECT ow;
    GetWindowRect(owner, &ow);
    int x = ow.left + ((ow.right - ow.left) - W) / 2;
    int y = ow.top + ((ow.bottom - ow.top) - H) / 3;

    HWND h = CreateWindowExW(ex, L"GLDialog", st.title.c_str(), style, x, y, W, H,
                             owner, nullptr, g_hInst, &st);
    if (!h) return false;
    ApplyTitleBar(h);

    EnableWindow(owner, FALSE);
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    SetFocus(st.e1);
    if (st.kind == 0 || st.kind == 1) SendMessageW(st.e1, EM_SETSEL, 0, -1);

    MSG msg = {};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0)) {
        if (st.waitKey) {                                          // ждём клавишу скриншота
            bool isKey = msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN ||
                         (msg.message == WM_KEYUP && msg.wParam == VK_SNAPSHOT);
            if (isKey) {
                UINT vk = (UINT)msg.wParam;
                if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN)
                    continue;                                          // ждём основную клавишу
                UINT mods = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) |
                            (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0) |
                            (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0);
                st.waitKey = false;
                if (!(vk == VK_ESCAPE && mods == 0)) { st.cKey = vk; st.cMods = mods; }   // Esc = отмена
                SetWindowTextW(GetDlgItem(h, ID_C_KEY), KeyBtnText(st.cKey, st.cMods).c_str());
                continue;
            }
            if (msg.message == WM_CHAR || msg.message == WM_SYSCHAR || msg.message == WM_KEYUP ||
                msg.message == WM_SYSKEYUP) continue;
        }
        // Enter / Esc в полях ввода = OK / Отмена
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE) &&
            (msg.hwnd == h || IsChild(h, msg.hwnd))) {
            wchar_t cls[16] = {};
            GetClassNameW(msg.hwnd, cls, 16);
            if (lstrcmpiW(cls, L"Button") != 0 && lstrcmpiW(cls, L"ComboBox") != 0) {
                SendMessageW(h, WM_COMMAND, (WPARAM)(msg.wParam == VK_RETURN ? IDOK : IDCANCEL), 0);
                continue;
            }
        }
        if (!IsDialogMessageW(h, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (!st.done) PostQuitMessage((int)msg.wParam);     // пришёл WM_QUIT

    EnableWindow(owner, TRUE);
    DestroyWindow(h);
    SetForegroundWindow(owner);
    return st.ok;
}

static bool InputDialog(const wchar_t* title, const wchar_t* prompt, const std::wstring& initial,
                        std::wstring& out) {
    DlgState st;
    st.kind = 0;
    st.title = title;
    st.prompt = prompt;
    st.text = initial;
    if (!RunModal(st, FS(420), FS(120))) return false;
    out = st.text;
    return true;
}

static bool GameDialog(const GameForm* init, const std::wstring& defCat, GameForm& out) {
    DlgState st;
    st.kind = 1;
    st.title = init ? TR(L"Изменить игру") : TR(L"Добавить игру");
    if (init) st.init = *init;
    else { st.init.category = defCat; st.init.srcMode = g_shaderSrc; }
    if (!RunModal(st, FS(560), FS(420))) return false;
    out = st.result;
    return true;
}

static void SettingsDialog() {
    DlgState st;
    st.kind = 2;
    st.title = TR(L"Настройки");
    st.sTheme = g_themeMode;
    st.sLang = g_lang.load();
    st.sText = g_userText;
    st.sSel = g_userSel;
    st.sBorder = g_userBorder;
    st.sFont = g_fontName;
    st.sFontPt = g_fontPt;
    st.sLock = g_lockCols;
    st.sScale = g_shaderScale;
    st.sSrc = g_shaderSrc;
    st.sMode = g_shaderMode;
    st.sDefShader = g_defaultShader;
    st.sShDir = g_shaderDir;
    if (!RunModal(st, FS(560), FS(564))) return;

    bool fontChanged = lstrcmpiW(g_fontName.c_str(), st.sFont.c_str()) != 0 || g_fontPt != st.sFontPt;
    bool langChanged = g_lang.load() != st.sLang;
    g_lang = st.sLang;
    g_themeMode = st.sTheme;
    g_userText = st.sText;
    g_userSel = st.sSel;
    g_userBorder = st.sBorder;
    g_fontName = st.sFont;
    g_fontPt = st.sFontPt;
    g_lockCols = st.sLock;
    g_shaderScale = st.sScale;
    g_shaderSrc = st.sSrc;
    g_shaderMode = st.sMode;
    g_defaultShader = st.sDefShader;
    g_shaderDir = st.sShDir;
    SettingsSave();
    ApplyThemeAll();
    if (fontChanged) ChangeFonts();
    if (langChanged) LanguageChanged();                     // перевести уже открытые окна
    if (st.openEditor) OpenShaderEditor(nullptr);
    if (st.openPad) OpenPadOptions(false);
}

// настройки скриншотов (открывается из «Настроек»)
static void ScreenshotDialog(HWND owner) {
    DlgState st;
    st.kind = 3;
    st.title = TR(L"Скриншоты из игры");
    st.cEnable = g_capEnabled;
    st.cShader = g_capWithShader;
    st.cKey = g_capKey;
    st.cMods = g_capMods;
    st.cFmt = g_capFormat;
    st.cRes = g_capRes;
    if (!RunModal(st, FS(560), FS(400), owner)) return;
    g_capEnabled = st.cEnable;
    g_capWithShader = st.cShader;
    g_capKey = st.cKey;
    g_capMods = st.cMods;
    g_capFormat = st.cFmt;
    g_capRes = st.cRes;
    SettingsSave();
}

// ----------------------------------------------------------------------------
//  Скриншоты из игры: чтение кадра, сохранение (PNG / JPEG / WebP через WIC)
// ----------------------------------------------------------------------------
#ifndef WM_OVERLAY_ERROR
#define WM_OVERLAY_ERROR (WM_APP + 1)
#endif
#define WM_SHOT_READY (WM_APP + 2)         // из потока оверлея: готов кадр для скриншота
#define WM_CAPTURE_KEY (WM_APP + 3)        // из клавиатурного хука: нажата клавиша скриншота

// какая игра запущена из лаунчера (для скриншотов)
static std::wstring g_capGameId, g_capDir;
static DWORD g_capPid = 0;
static std::atomic<HWND> g_capWnd(nullptr);                 // окно игры, если оно уже найдено
static std::atomic<HWND> g_ovTarget(nullptr);               // окно, на которое сейчас наложен шейдер
static std::atomic<int> g_capRequest(0);                    // 0 нет, 1 кадр игры, 2 кадр после шейдера
static std::wstring g_capReqGame;                           // для какой игры запрошен скриншот

static bool CapBelongs(HWND fg);

#define WM_OPEN_EDITOR (WM_APP + 4)                         // из клавиатурного хука: открыть редактор шейдеров
static std::atomic<HWND> g_edWnd(nullptr);                  // окно редактора шейдеров (если открыто)
static HWND g_edTarget = nullptr;                           // окно игры, поверх которого открыт редактор
static RECT g_edRect = {};                                  // рабочая область монитора (без панели Windows), на которую растянут редактор
static bool g_edGameMinimized = false;                      // редактор свернул игру (вернуть при закрытии)
static bool g_edLauncherWasMin = false;                     // лаунчер был свёрнут: свернуть снова при закрытии
static bool g_edResume = false;                             // оверлей работал до открытия редактора
static std::wstring g_edResumePreset, g_edPending;          // пресет оверлея до редактора / пресет, выбранный в редакторе
static int g_edResumeSrc = 0;
static HWND g_edReturnWnd = nullptr;                        // окно игры, которому вернуть фокус после закрытия
static std::wstring g_ovLastPreset;                         // с каким пресетом запускался оверлей
static int g_ovLastSrc = 0;
static std::mutex g_ovReloadMutex;                          // смена пресета оверлея «на лету»
static std::wstring g_ovReloadPath;
static std::atomic<bool> g_ovReload(false);

// вывести окно на передний план, даже если сейчас активна игра
static void ForceForeground(HWND h) {
    HWND fg = GetForegroundWindow();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    DWORD cur = GetCurrentThreadId();
    bool attach = fgTid && fgTid != cur;
    if (attach) AttachThreadInput(fgTid, cur, TRUE);
    ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
    BringWindowToTop(h);
    SetActiveWindow(h);
    if (attach) AttachThreadInput(fgTid, cur, FALSE);
}

struct ShotData {
    std::vector<BYTE> px;                                   // BGRA, строки без выравнивания
    int w = 0, h = 0;
    std::wstring gameId;
};

static void PostUiError(const std::wstring& text) {
    if (g_hwnd) PostMessageW(g_hwnd, WM_OVERLAY_ERROR, 0, (LPARAM)new std::wstring(text));
}

static float HalfToFloat(unsigned short hf) {
    unsigned s = (hf >> 15) & 1, e = (hf >> 10) & 31, m = hf & 1023;
    float v;
    if (e == 0) v = (float)m * (1.0f / 16777216.0f);
    else if (e == 31) v = 65504.0f;
    else v = (1.0f + (float)m / 1024.0f) * (float)(1u << e) / 32768.0f;
    return s ? -v : v;
}

static BYTE ToneByte(float v) {
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    return (BYTE)(powf(v, 1.0f / 2.2f) * 255.0f + 0.5f);
}

// копирует текстуру GPU в память (BGRA, альфа = 255)
static bool ReadbackTexture(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, ShotData& out) {
    D3D11_TEXTURE2D_DESC d = {};
    tex->GetDesc(&d);
    ComPtr<ID3D11Texture2D> st;
    if (d.Usage == D3D11_USAGE_STAGING && (d.CPUAccessFlags & D3D11_CPU_ACCESS_READ)) {
        st = tex;
    } else {
        D3D11_TEXTURE2D_DESC sd = d;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sd.MiscFlags = 0;
        if (FAILED(dev->CreateTexture2D(&sd, nullptr, &st))) return false;
        ctx->CopyResource(st.Get(), tex);
    }
    D3D11_MAPPED_SUBRESOURCE m = {};
    if (FAILED(ctx->Map(st.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;

    int w = (int)d.Width, h = (int)d.Height;
    out.w = w;
    out.h = h;
    out.px.assign((size_t)w * h * 4, 0);
    bool ok = true;
    for (int y = 0; y < h && ok; ++y) {
        const BYTE* src = (const BYTE*)m.pData + (size_t)y * m.RowPitch;
        BYTE* dst = out.px.data() + (size_t)y * w * 4;
        switch (d.Format) {
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8X8_UNORM:
        case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
            memcpy(dst, src, (size_t)w * 4);
            break;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
            for (int x = 0; x < w; ++x) {
                dst[x * 4 + 0] = src[x * 4 + 2];
                dst[x * 4 + 1] = src[x * 4 + 1];
                dst[x * 4 + 2] = src[x * 4 + 0];
            }
            break;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            for (int x = 0; x < w; ++x) {
                unsigned v = ((const unsigned*)src)[x];
                dst[x * 4 + 2] = (BYTE)((v & 1023) >> 2);
                dst[x * 4 + 1] = (BYTE)(((v >> 10) & 1023) >> 2);
                dst[x * 4 + 0] = (BYTE)(((v >> 20) & 1023) >> 2);
            }
            break;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:                 // HDR-рабочий стол: грубо приводим к 8 бит
            for (int x = 0; x < w; ++x) {
                const unsigned short* p = (const unsigned short*)src + x * 4;
                dst[x * 4 + 2] = ToneByte(HalfToFloat(p[0]));
                dst[x * 4 + 1] = ToneByte(HalfToFloat(p[1]));
                dst[x * 4 + 0] = ToneByte(HalfToFloat(p[2]));
            }
            break;
        default:
            ok = false;
        }
    }
    ctx->Unmap(st.Get(), 0);
    if (ok)
        for (size_t i = 3; i < out.px.size(); i += 4) out.px[i] = 255;
    return ok;
}

// сохранение через WIC; fmt: 0 = PNG, 1 = JPEG, 2 = WebP (нужен кодек WebP в Windows)
static bool SaveBgraWic(const BYTE* px, int w, int h, int outW, int outH, const std::wstring& path, int fmt,
                        std::wstring& err) {
    static const GUID kWebp = { 0xe094b0e2, 0x67f2, 0x45b3, { 0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3 } };
    ComPtr<IWICImagingFactory> fac;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac));
    if (FAILED(hr)) { err = TR(L"Не удалось запустить компонент работы с изображениями (WIC)."); return false; }

    ComPtr<IWICBitmap> bmp;
    hr = fac->CreateBitmapFromMemory((UINT)w, (UINT)h, GUID_WICPixelFormat32bppBGRA, (UINT)w * 4,
                                     (UINT)((size_t)w * h * 4), const_cast<BYTE*>(px), &bmp);
    if (FAILED(hr)) { err = TR(L"Не удалось подготовить изображение."); return false; }
    ComPtr<IWICBitmapSource> src;
    bmp.As(&src);
    if (outW != w || outH != h) {                                      // нужное разрешение
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(fac->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(bmp.Get(), (UINT)outW, (UINT)outH, WICBitmapInterpolationModeFant)))
            scaler.As(&src);
        else { outW = w; outH = h; }
    }

    GUID container = fmt == 1 ? GUID_ContainerFormatJpeg : (fmt == 2 ? kWebp : GUID_ContainerFormatPng);
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    hr = fac->CreateEncoder(container, nullptr, &enc);
    if (FAILED(hr)) {
        err = fmt == 2 ? TR(L"В Windows нет кодека WebP.") : TR(L"Не найден кодек для выбранного формата.");
        return false;
    }
    if (FAILED(fac->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE))) {
        err = TR(L"Не удалось создать файл скриншота:\n") + path;
        return false;
    }
    bool ok = false;
    do {
        if (FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache))) break;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IPropertyBag2> bag;
        if (FAILED(enc->CreateNewFrame(&frame, &bag))) break;
        if (bag && fmt != 0) {                                         // качество JPEG / WebP = 90%
            PROPBAG2 opt = {};
            opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_R4;
            v.fltVal = 0.9f;
            bag->Write(1, &opt, &v);
        }
        if (FAILED(frame->Initialize(bag.Get()))) break;
        if (FAILED(frame->SetSize((UINT)outW, (UINT)outH))) break;
        WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
        frame->SetPixelFormat(&pf);                                    // кодек может выбрать свой формат
        ComPtr<IWICBitmapSource> toWrite = src;
        if (!IsEqualGUID(pf, GUID_WICPixelFormat32bppBGRA)) {
            ComPtr<IWICFormatConverter> conv;
            if (FAILED(fac->CreateFormatConverter(&conv)) ||
                FAILED(conv->Initialize(src.Get(), pf, WICBitmapDitherTypeNone, nullptr, 0.0,
                                        WICBitmapPaletteTypeCustom))) break;
            conv.As(&toWrite);
        }
        if (FAILED(frame->WriteSource(toWrite.Get(), nullptr))) break;
        if (FAILED(frame->Commit())) break;
        if (FAILED(enc->Commit())) break;
        ok = true;
    } while (false);
    stream.Reset();
    enc.Reset();
    if (!ok) {
        DeleteFileW(path.c_str());
        err = TR(L"Не удалось сохранить скриншот.");
    }
    return ok;
}

// кадр полностью чёрный? (признак того, что захват не получил картинку игры)
static bool IsBlankShot(const ShotData& sd) {
    if (sd.px.empty()) return true;
    size_t n = (size_t)sd.w * sd.h;
    const uint32_t* p = (const uint32_t*)sd.px.data();
    for (size_t i = 0; i < n; i += 5)
        if (p[i] & 0x00FFFFFF) return false;
    return true;
}

static const wchar_t kBlankShotMsg[] =
    L"Скриншот получился чёрным: картинка игры не захватилась.\n\n"
    L"Частые причины: игра в «настоящем» полноэкранном режиме (переключите её на режим «окно» или "
    L"«окно без рамки»), защита игры от захвата экрана, либо включён HDR. Попробуйте ещё раз - первый "
    L"кадр после запуска захвата иногда бывает пустым.";

// запасной способ: копирование области экрана средствами GDI (экранные координаты)
static bool GdiCapture(const RECT& r, ShotData& out) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w < 1 || h < 1) return false;
    HDC sdc = GetDC(nullptr);
    HDC mdc = CreateCompatibleDC(sdc);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;                          // строки сверху вниз
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (bmp && bits) {
        HGDIOBJ old = SelectObject(mdc, bmp);
        ok = BitBlt(mdc, 0, 0, w, h, sdc, r.left, r.top, SRCCOPY | CAPTUREBLT) != FALSE;
        SelectObject(mdc, old);
        if (ok) {
            out.w = w;
            out.h = h;
            out.px.assign((const BYTE*)bits, (const BYTE*)bits + (size_t)w * h * 4);
            for (size_t i = 3; i < out.px.size(); i += 4) out.px[i] = 255;
        }
    }
    if (bmp) DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
    return ok;
}

// одноразовый захват окна без шейдерного оверлея (DXGI Desktop Duplication)
static bool OneShotCapture(HWND target, ShotData& out, std::wstring& err) {
    HMONITOR mon = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    ComPtr<IDXGIFactory1> fac;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&fac)))) { err = TR(L"Не удалось создать DXGI."); return false; }

    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    RECT monRect = {};
    bool found = false;
    for (UINT a = 0; fac->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        for (UINT i = 0; !found; ++i) {
            ComPtr<IDXGIOutput> o;
            if (adapter->EnumOutputs(i, &o) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC d = {};
            o->GetDesc(&d);
            if (d.Monitor == mon) { output = o; monRect = d.DesktopCoordinates; found = true; }
        }
        if (found) break;
    }
    if (!found) { err = TR(L"Не найден монитор окна игры."); return false; }

    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0 };
    if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                 levels, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) {
        err = TR(L"Не удалось создать устройство Direct3D 11.");
        return false;
    }
    ComPtr<IDXGIOutput1> out1;
    ComPtr<IDXGIOutputDuplication> dup;
    if (FAILED(output.As(&out1)) || FAILED(out1->DuplicateOutput(dev.Get(), &dup))) {
        err = TR(L"Не удалось захватить экран. Игра должна работать в окне или в режиме «окно без рамки».");
        return false;
    }
    DXGI_OUTDUPL_DESC dd = {};
    dup->GetDesc(&dd);

    RECT cr, crop;
    GetClientRect(target, &cr);
    POINT tl = { 0, 0 };
    ClientToScreen(target, &tl);
    RECT r = { tl.x, tl.y, tl.x + cr.right, tl.y + cr.bottom };
    if (!IntersectRect(&crop, &r, &monRect) || crop.right - crop.left < 16 || crop.bottom - crop.top < 16) {
        err = TR(L"Окно игры не видно на экране.");
        return false;
    }

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)(crop.right - crop.left);
    td.Height = (UINT)(crop.bottom - crop.top);
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = dd.ModeDesc.Format;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> st;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, &st))) { err = TR(L"Не удалось создать буфер кадра."); return false; }
    D3D11_BOX box = { (UINT)(crop.left - monRect.left), (UINT)(crop.top - monRect.top), 0,
                      (UINT)(crop.right - monRect.left), (UINT)(crop.bottom - monRect.top), 1 };

    // Первый кадр после создания дублирования часто пустой (в нём менялся только курсор),
    // поэтому ждём кадр, в котором рабочий стол реально обновился.
    bool got = false;
    DWORD t0 = GetTickCount();
    while (!got && GetTickCount() - t0 < 1500) {
        ComPtr<IDXGIResource> res;
        DXGI_OUTDUPL_FRAME_INFO fi = {};
        HRESULT hr = dup->AcquireNextFrame(100, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) continue;
        if (FAILED(hr)) break;
        bool real = fi.LastPresentTime.QuadPart != 0 && fi.AccumulatedFrames > 0;
        if (real || GetTickCount() - t0 > 700) {
            ComPtr<ID3D11Texture2D> desk;
            res.As(&desk);
            ctx->CopySubresourceRegion(st.Get(), 0, 0, 0, 0, desk.Get(), 0, &box);
            dup->ReleaseFrame();
            if (ReadbackTexture(dev.Get(), ctx.Get(), st.Get(), out) && !IsBlankShot(out)) got = true;
            continue;
        }
        dup->ReleaseFrame();
    }
    dup.Reset();
    if (!got) {                                          // запасной способ - обычное копирование экрана
        ShotData g;
        if (GdiCapture(crop, g) && !IsBlankShot(g)) { out = std::move(g); got = true; }
    }
    if (!got) { err = TR(kBlankShotMsg); return false; }
    return true;
}

// готовый кадр -> файл в папке скриншотов игры -> показ в окне лаунчера (главный поток)
static void OnShotReady(ShotData* raw) {
    std::unique_ptr<ShotData> sd(raw);
    if (!sd || sd->px.empty()) return;
    if (IsBlankShot(*sd)) { Warn(TR(kBlankShotMsg)); return; }
    std::wstring gameId = sd->gameId;
    if (!FindGame(gameId)) return;

    int fmt = IMax(0, IMin(g_capFormat, 2));
    int ow = sd->w, oh = sd->h;
    if (g_capRes > 0 && g_capRes < (int)ARRAYSIZE(kShotRes)) {        // вписываем в выбранное разрешение
        double s = (double)kShotRes[g_capRes][0] / sd->w;
        double s2 = (double)kShotRes[g_capRes][1] / sd->h;
        if (s2 < s) s = s2;
        ow = IMax(1, (int)(sd->w * s + 0.5));
        oh = IMax(1, (int)(sd->h * s + 0.5));
    }

    std::wstring rel, err;
    for (int attempt = 0; attempt < 2; ++attempt) {
        Game* g = FindGame(gameId);
        if (!g) return;
        const wchar_t* ext = fmt == 1 ? L".jpg" : (fmt == 2 ? L".webp" : L".png");
        rel = NewShotRel(g, ext);
        if (SaveBgraWic(sd->px.data(), sd->w, sd->h, ow, oh, ShotPath(rel), fmt, err)) break;
        if (fmt == 2) {                                               // нет WebP - сохраняем как PNG
            Warn(TR(L"Не удалось сохранить скриншот в WebP (в Windows не установлен кодек WebP).\n"
                 L"Этот скриншот сохранён как PNG. Установите «Расширения для изображений WebP» из "
                 L"Microsoft Store или выберите другой формат в «Настройки → Скриншоты»."));
            fmt = 0;
            continue;
        }
        Warn(err);
        return;
    }
    Game* g = FindGame(gameId);
    if (!g || !FileExists(ShotPath(rel))) return;
    g->shots.push_back(rel);
    LibSave();
    MessageBeep(MB_OK);
    if (g_curGameId == g->id) LoadShots((int)g->shots.size() - 1);    // сразу показываем в лаунчере
}

// ----------------------------------------------------------------------------
//  Шейдеры RetroArch (slang) поверх окна игры - без RetroArch и его ядер
//
//  Как это работает:
//    1. Область окна игры захватывается через DXGI Desktop Duplication.
//    2. Кадр прогоняется через цепочку шейдеров librashader (Direct3D 11) - это тот
//       самый движок, который исполняет пресеты RetroArch (.slangp).
//    3. Результат показывается в окне поверх игры, прозрачном для мыши и исключённом
//       из захвата (WDA_EXCLUDEFROMCAPTURE, Windows 10 версии 2004+).
//  Ограничение: игра должна быть в окне или в режиме «окно без рамки».
// ----------------------------------------------------------------------------
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#define WM_OVERLAY_ERROR (WM_APP + 1)

using Microsoft::WRL::ComPtr;

static std::mutex g_ovMutex;
static std::thread g_ovThread;
static std::atomic<bool> g_ovStop(false), g_ovActive(false), g_quitting(false);

// ошибки из фоновых потоков показываются в главном потоке
static void PostOverlayError(const std::wstring& text) {
    Log(L"Оверлей, ошибка: %ls", text.c_str());
    if (g_hwnd) PostMessageW(g_hwnd, WM_OVERLAY_ERROR, 0, (LPARAM)new std::wstring(text));
}

static std::wstring HrText(const wchar_t* what, HRESULT hr) {
    wchar_t buf[64];
    swprintf_s(buf, TR(L" (код 0x%08X)"), (unsigned)hr);
    return std::wstring(what) + buf;
}

#if HAVE_LIBRASHADER
// --- загрузка librashader.dll (через librashader_ld.h) ---
static libra_instance_t g_libra;

// Тип пресета называется по-разному в разных версиях librashader.h
// (libra_preset_t / libra_shader_preset_t), поэтому берём его прямо из сигнатуры preset_create.
template <typename F> struct LibraPresetArg;
template <typename R, typename A, typename B> struct LibraPresetArg<R (*)(A, B)> {
    typedef typename std::remove_pointer<B>::type type;
};
typedef LibraPresetArg<decltype(g_libra.preset_create)>::type LibraPreset;
static bool g_libraTried = false, g_libraOk = false;

static bool EnsureLibra() {
    if (g_libraTried) return g_libraOk;
    g_libraTried = true;
    SetDllDirectoryW(g_dataDir.c_str());                 // librashader.dll можно положить и в launcher_data
    g_libra = librashader_load_instance();
    g_libraOk = g_libra.instance_abi_version != nullptr && g_libra.instance_abi_version() != 0;
    return g_libraOk;
}

struct Overlay {
    HWND target = nullptr, wnd = nullptr;
    std::wstring preset;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dup;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Texture2D> srcTex;
    ComPtr<ID3D11ShaderResourceView> srcSrv;
    DXGI_FORMAT srcFmt = DXGI_FORMAT_B8G8R8A8_UNORM;
    HMONITOR mon = nullptr;
    RECT monRect = {};
    int curW = 0, curH = 0;
    size_t frame = 0;
    libra_d3d11_filter_chain_t chain = NULL;

    // уменьшение кадра до «родного» размера игры (для шейдеров сглаживания)
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11Texture2D> lowTex;
    ComPtr<ID3D11ShaderResourceView> lowSrv;
    ComPtr<ID3D11RenderTargetView> lowRtv;
    int lowW = 0, lowH = 0;
    float scaleX = 1, scaleY = 1, offX = 0, offY = 0;
    bool useLow = false;
    int detN = 1, detOffX = 0, detOffY = 0;               // найденное целочисленное увеличение игры
    int candN = 0, candX = 0, candY = 0, candCount = 0;
    bool detDone = false;
    DWORD lastDetect = 0;
    int srcMode = 0;                                      // источник для шейдера (общий или свой у игры)
};

static LRESULT CALLBACK OverlayWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(h, m, w, l);
}

static void OverlayReleaseGpu(Overlay& o) {
    if (o.chain) g_libra.d3d11_filter_chain_free(&o.chain);
    o.rtv.Reset();
    o.lowRtv.Reset();
    o.lowSrv.Reset();
    o.lowTex.Reset();
    o.vs.Reset();
    o.ps.Reset();
    o.cb.Reset();
    o.useLow = false;
    o.lowW = o.lowH = 0;
    o.detN = 1;
    o.detDone = false;
    o.candCount = 0;
    o.srcSrv.Reset();
    o.srcTex.Reset();
    o.swap.Reset();
    o.dup.Reset();
    if (o.ctx) o.ctx->ClearState();
    o.ctx.Reset();
    o.dev.Reset();
    o.curW = o.curH = 0;
}

// ----------------------------------------------------------------------------
//  Исходное разрешение для шейдеров.
//  Шейдеры сглаживания (xBR, hqx, scalefx, nnedi3, eagle, xBRZ ...) рассчитаны на маленькую картинку,
//  как в эмуляторе (например, 320x240), которую они сами увеличивают. Кадр игры в окне уже увеличен
//  (скажем, до 1920x1080), и шейдеру нечего сглаживать. Поэтому кадр сначала уменьшается обратно
//  до «родного» размера игры (точечной выборкой, без размытия), а шейдер увеличивает его до окна.
// ----------------------------------------------------------------------------
static const char kDownscaleHlsl[] =
    "cbuffer C : register(b0) { float2 scale; float2 origin; };\n"
    "Texture2D<float4> src : register(t0);\n"
    "float4 vs(uint id : SV_VertexID) : SV_Position {\n"
    "    float2 p = float2((id << 1) & 2, id & 2);\n"
    "    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);\n"
    "}\n"
    "float4 ps(float4 pos : SV_Position) : SV_Target {\n"
    "    uint w, h; src.GetDimensions(w, h);\n"
    "    int2 q = int2(floor(pos.xy * scale + origin));\n"
    "    q = clamp(q, int2(0, 0), int2((int)w - 1, (int)h - 1));\n"
    "    return src.Load(int3(q, 0));\n"
    "}\n";

static ComPtr<ID3DBlob> CompileHlsl(const char* entry, const char* target) {
    static HMODULE mod = LoadLibraryW(L"d3dcompiler_47.dll");
    static pD3DCompile fn = mod ? (pD3DCompile)GetProcAddress(mod, "D3DCompile") : nullptr;
    ComPtr<ID3DBlob> code, errs;
    if (!fn) return nullptr;
    if (FAILED(fn(kDownscaleHlsl, sizeof(kDownscaleHlsl) - 1, nullptr, nullptr, nullptr, entry, target, 0, 0,
                  &code, &errs)))
        return nullptr;
    return code;
}

static void OverlayCreateDownscale(Overlay& o) {
    ComPtr<ID3DBlob> vsb = CompileHlsl("vs", "vs_5_0");
    ComPtr<ID3DBlob> psb = CompileHlsl("ps", "ps_5_0");
    if (!vsb || !psb) return;
    if (FAILED(o.dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &o.vs))) return;
    if (FAILED(o.dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &o.ps))) {
        o.vs.Reset();
        return;
    }
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = 16;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(o.dev->CreateBuffer(&bd, nullptr, &o.cb))) {
        o.vs.Reset();
        o.ps.Reset();
    }
}

// выбирает размер «исходной» картинки по настройке (и по найденному увеличению в режиме «Авто»)
static bool OverlayUpdateSource(Overlay& o) {
    int w = o.curW, h = o.curH;
    int lw = w, lh = h;
    float sx = 1, sy = 1, ox = 0, oy = 0;
    bool low = false;
    const int mode = o.srcMode;
    if (mode == 0 && o.detN > 1) {
        int n = o.detN;
        lw = (w - o.detOffX) / n;
        lh = (h - o.detOffY) / n;
        sx = sy = (float)n;
        ox = (float)o.detOffX;
        oy = (float)o.detOffY;
        low = true;
    } else if (mode >= 2 && mode <= 7) {
        static const int f[] = { 1, 1, 2, 3, 4, 5, 6, 8 };
        int n = f[mode];
        lw = w / n;
        lh = h / n;
        sx = sy = (float)n;
        low = true;
    } else if (mode >= 8 && mode <= 12) {
        static const int lines[] = { 240, 360, 480, 540, 720 };
        int tl = lines[mode - 8];
        if (tl < h) {
            lh = tl;
            lw = (int)((double)w * tl / h + 0.5);
            sx = (float)w / lw;
            sy = (float)h / lh;
            low = true;
        }
    }
    if (low && (lw < 8 || lh < 8 || !o.vs || !o.ps || !o.cb)) low = false;
    if (!low) { o.useLow = false; return true; }

    if (!o.lowTex || o.lowW != lw || o.lowH != lh) {
        o.lowRtv.Reset();
        o.lowSrv.Reset();
        o.lowTex.Reset();
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = (UINT)lw;
        td.Height = (UINT)lh;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        if (FAILED(o.dev->CreateTexture2D(&td, nullptr, &o.lowTex)) ||
            FAILED(o.dev->CreateShaderResourceView(o.lowTex.Get(), nullptr, &o.lowSrv)) ||
            FAILED(o.dev->CreateRenderTargetView(o.lowTex.Get(), nullptr, &o.lowRtv))) {
            o.lowRtv.Reset();
            o.lowSrv.Reset();
            o.lowTex.Reset();
            o.useLow = false;
            return false;
        }
        o.lowW = lw;
        o.lowH = lh;
    }
    o.scaleX = sx;
    o.scaleY = sy;
    o.offX = ox;
    o.offY = oy;
    o.useLow = true;
    return true;
}

// кадр игры (srcSrv) -> уменьшенная копия (lowSrv)
static void OverlayDownscale(Overlay& o) {
    ID3D11DeviceContext* c = o.ctx.Get();
    float cbData[4] = { o.scaleX, o.scaleY, o.offX, o.offY };
    c->UpdateSubresource(o.cb.Get(), 0, nullptr, cbData, 0, 0);
    ID3D11RenderTargetView* rtv = o.lowRtv.Get();
    c->OMSetRenderTargets(1, &rtv, nullptr);
    D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)o.lowW, (float)o.lowH, 0.0f, 1.0f };
    c->RSSetViewports(1, &vp);
    c->RSSetState(nullptr);
    c->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    c->OMSetDepthStencilState(nullptr, 0);
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(o.vs.Get(), nullptr, 0);
    c->PSSetShader(o.ps.Get(), nullptr, 0);
    ID3D11Buffer* cb = o.cb.Get();
    c->PSSetConstantBuffers(0, 1, &cb);
    ID3D11ShaderResourceView* srv = o.srcSrv.Get();
    c->PSSetShaderResources(0, 1, &srv);
    c->Draw(3, 0);
    ID3D11ShaderResourceView* noSrv = nullptr;
    c->PSSetShaderResources(0, 1, &noSrv);
    ID3D11RenderTargetView* noRtv = nullptr;
    c->OMSetRenderTargets(1, &noRtv, nullptr);
}

static int GcdInt(int a, int b) {
    while (b) { int t = a % b; a = b; b = t; }
    return a;
}

// Ищет целочисленное увеличение «пиксельной» картинки: границы цветов должны идти строго через каждые N пикселей.
// Возвращает 0 (мало данных), 1 (увеличения нет) или N >= 2; offX / offY - где начинается первый блок.
static int DetectIntegerScale(const ShotData& sd, int& offX, int& offY) {
    const int w = sd.w, h = sd.h;
    if (w < 64 || h < 64) return 0;
    const uint32_t* px = (const uint32_t*)sd.px.data();
    std::vector<int> xs, ys;
    const int rows = 64, cols = 64;
    for (int r = 0; r < rows; ++r) {
        int y = (int)((long long)(r * 2 + 1) * h / (rows * 2));
        const uint32_t* row = px + (size_t)y * w;
        for (int x = 1; x < w; ++x)
            if (row[x] != row[x - 1]) xs.push_back(x);
    }
    for (int c = 0; c < cols; ++c) {
        int x = (int)((long long)(c * 2 + 1) * w / (cols * 2));
        for (int y = 1; y < h; ++y)
            if (px[(size_t)y * w + x] != px[(size_t)(y - 1) * w + x]) ys.push_back(y);
    }
    if (xs.size() < 150 || ys.size() < 150) return 0;

    auto best = [](const std::vector<int>& v, int& off) {
        int bestN = 1;
        off = 0;
        for (int n = 2; n <= 12; ++n) {
            int cnt[12] = {};
            for (int p : v) cnt[p % n]++;
            int mx = 0, mo = 0;
            for (int o = 0; o < n; ++o)
                if (cnt[o] > mx) { mx = cnt[o]; mo = o; }
            if ((double)mx >= 0.88 * (double)v.size()) { bestN = n; off = mo; }   // берём наибольшее подходящее N
        }
        return bestN;
    };
    int ox = 0, oy = 0;
    int nx = best(xs, ox), ny = best(ys, oy);
    if (nx < 2 || ny < 2) return 1;
    int n = GcdInt(nx, ny);
    if (n < 2) return 1;
    offX = ox % n;
    offY = oy % n;
    return n;
}

// режим «Авто»: раз в несколько секунд проверяем кадр; смену принимаем после двух одинаковых результатов подряд
static void OverlayDetect(Overlay& o) {
    ShotData sd;
    o.lastDetect = GetTickCount();
    if (!ReadbackTexture(o.dev.Get(), o.ctx.Get(), o.srcTex.Get(), sd)) return;
    int ox = 0, oy = 0;
    int n = DetectIntegerScale(sd, ox, oy);
    if (n == 0) return;                                   // мало данных (например, заставка) - оставляем как есть
    if (n == o.candN && ox == o.candX && oy == o.candY) ++o.candCount;
    else { o.candN = n; o.candX = ox; o.candY = oy; o.candCount = 1; }
    if (o.candCount < 2) return;
    o.detDone = true;
    if (n != o.detN || ox != o.detOffX || oy != o.detOffY) {
        o.detN = n;
        o.detOffX = ox;
        o.detOffY = oy;
        OverlayUpdateSource(o);
    }
}

// устройство на видеокарте монитора с игрой + дублирование этого монитора
static bool OverlayInitGpu(Overlay& o, std::wstring& err) {
    o.mon = MonitorFromWindow(o.target, MONITOR_DEFAULTTONEAREST);
    ComPtr<IDXGIFactory1> fac;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&fac));
    if (FAILED(hr)) { err = HrText(TR(L"Не удалось создать DXGI"), hr); return false; }

    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    bool found = false;
    for (UINT a = 0; fac->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        for (UINT i = 0; !found; ++i) {
            ComPtr<IDXGIOutput> out;
            if (adapter->EnumOutputs(i, &out) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC d = {};
            out->GetDesc(&d);
            if (d.Monitor == o.mon) {
                output = out;
                o.monRect = d.DesktopCoordinates;
                found = true;
            }
        }
        if (found) break;
    }
    if (!found) { err = TR(L"Не найден монитор, на котором находится окно игры."); return false; }

    D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0 };
    hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                           levels, 1, D3D11_SDK_VERSION, &o.dev, nullptr, &o.ctx);
    if (FAILED(hr)) { err = HrText(TR(L"Не удалось создать устройство Direct3D 11"), hr); return false; }
    {
        ComPtr<IDXGIDevice1> d1;                         // не копить очередь кадров: меньше задержка и нагрузка
        if (SUCCEEDED(o.dev.As(&d1))) d1->SetMaximumFrameLatency(1);
    }
    OverlayCreateDownscale(o);                           // шейдер уменьшения кадра (если не вышло - работаем без него)

    ComPtr<IDXGIOutput1> out1;
    hr = output.As(&out1);
    if (FAILED(hr)) { err = HrText(TR(L"Захват экрана недоступен (нужна Windows 8 или новее)"), hr); return false; }
    hr = out1->DuplicateOutput(o.dev.Get(), &o.dup);
    if (FAILED(hr)) {
        err = HrText(TR(L"Не удалось начать захват экрана"), hr) +
              TR(L"\n\nЧастые причины: игра в «настоящем» полноэкранном режиме (переключите на окно или "
              L"«окно без рамки»), несколько видеокарт, либо уже работает другое приложение с захватом экрана.");
        return false;
    }
    DXGI_OUTDUPL_DESC dd = {};
    o.dup->GetDesc(&dd);
    o.srcFmt = dd.ModeDesc.Format;
    o.curW = o.curH = 0;
    return true;
}

static bool OverlayCreateChain(Overlay& o, std::wstring& err) {
    std::string path = WToUtf8(o.preset);
    LibraPreset preset = NULL;
    libra_error_t e = g_libra.preset_create(path.c_str(), &preset);
    if (e) {
        g_libra.error_free(&e);
        err = TR(L"Не удалось прочитать пресет шейдера:\n") + o.preset +
              TR(L"\n\nУбедитесь, что это файл .slangp и что все шейдеры, на которые он ссылается, лежат на своих местах.");
        return false;
    }
    e = g_libra.d3d11_filter_chain_create(&preset, o.dev.Get(), nullptr, &o.chain);   // (preset, device, options, out)
    if (preset) g_libra.preset_free(&preset);            // при успехе preset уже принят библиотекой
    if (e) {
        g_libra.error_free(&e);
        err = TR(L"Не удалось скомпилировать шейдеры пресета:\n") + o.preset;
        return false;
    }
    return true;
}

// один кадр: o.srcSrv -> цепочка шейдеров -> o.rtv
// сигнатура: (chain, device_context, frame_count, image SRV, out RTV, viewport*, mvp*, options*)
static bool OverlayRunChain(Overlay& o) {
    ID3D11ShaderResourceView* input = o.srcSrv.Get();
    if (o.useLow && o.lowSrv) {                        // шейдеру нужна картинка «как в игре», а не растянутая на окно
        OverlayDownscale(o);
        input = o.lowSrv.Get();
    }
    libra_error_t e = g_libra.d3d11_filter_chain_frame(&o.chain, o.ctx.Get(), o.frame++, input,
                                                       o.rtv.Get(), nullptr, nullptr, nullptr);
    if (e) { g_libra.error_free(&e); return false; }
    return true;
}

// оверлей всегда выше игры, но ниже окна редактора шейдеров (иначе редактор «пропадает» под оверлеем)
static void OverlayRaise(HWND wnd) {
    HWND ed = g_edWnd.load();
    SetWindowPos(wnd, (ed && IsWindow(ed)) ? ed : HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

// текстура-источник и swapchain под размер области захвата; окно-оверлей ставится на место
static bool OverlayResize(Overlay& o, const RECT& crop, std::wstring& err) {
    int w = crop.right - crop.left, h = crop.bottom - crop.top;
    int bw = IMax(16, w * g_shaderScale / 100), bh = IMax(16, h * g_shaderScale / 100);   // размер вывода шейдера
    {
        HWND ed = g_edWnd.load();
        SetWindowPos(o.wnd, (ed && IsWindow(ed)) ? ed : HWND_TOPMOST, crop.left, crop.top, w, h, SWP_NOACTIVATE);
    }
    if (w == o.curW && h == o.curH) return true;

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = o.srcFmt;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    o.srcSrv.Reset();
    o.srcTex.Reset();
    HRESULT hr = o.dev->CreateTexture2D(&td, nullptr, &o.srcTex);
    if (FAILED(hr)) { err = HrText(TR(L"Не удалось создать текстуру захвата"), hr); return false; }
    hr = o.dev->CreateShaderResourceView(o.srcTex.Get(), nullptr, &o.srcSrv);
    if (FAILED(hr)) { err = HrText(TR(L"Не удалось создать SRV"), hr); return false; }

    o.rtv.Reset();
    if (!o.swap) {
        ComPtr<IDXGIDevice> dxgiDev;
        o.dev.As(&dxgiDev);
        ComPtr<IDXGIAdapter> ad;
        dxgiDev->GetAdapter(&ad);
        ComPtr<IDXGIFactory2> fac2;
        ad->GetParent(IID_PPV_ARGS(&fac2));
        DXGI_SWAP_CHAIN_DESC1 sd = {};
        sd.Width = (UINT)bw;
        sd.Height = (UINT)bh;
        sd.Scaling = DXGI_SCALING_STRETCH;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        hr = fac2->CreateSwapChainForHwnd(o.dev.Get(), o.wnd, &sd, nullptr, nullptr, &o.swap);
        if (FAILED(hr)) { err = HrText(TR(L"Не удалось создать swapchain оверлея"), hr); return false; }
        fac2->MakeWindowAssociation(o.wnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    } else {
        hr = o.swap->ResizeBuffers(0, (UINT)bw, (UINT)bh, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) { err = HrText(TR(L"Не удалось изменить размер swapchain"), hr); return false; }
    }
    ComPtr<ID3D11Texture2D> bb;
    hr = o.swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    if (SUCCEEDED(hr)) hr = o.dev->CreateRenderTargetView(bb.Get(), nullptr, &o.rtv);
    if (FAILED(hr)) { err = HrText(TR(L"Не удалось создать RTV"), hr); return false; }
    o.curW = w;
    o.curH = h;
    return true;
}

// видимая часть клиентской области окна игры на мониторе, в экранных координатах
static bool OverlayComputeCrop(const Overlay& o, RECT& out) {
    RECT cr;
    if (!GetClientRect(o.target, &cr)) return false;
    POINT tl = { 0, 0 };
    ClientToScreen(o.target, &tl);
    RECT r = { tl.x, tl.y, tl.x + cr.right, tl.y + cr.bottom };
    if (!IntersectRect(&out, &r, &o.monRect)) return false;
    return (out.right - out.left) >= 16 && (out.bottom - out.top) >= 16;
}

// смена пресета шейдеров без перезапуска оверлея: новая цепочка создаётся, и только потом заменяет старую
static void OverlayReloadPreset(Overlay& o, const std::wstring& path) {
    libra_d3d11_filter_chain_t old = o.chain;
    o.chain = NULL;
    std::wstring prev = o.preset;
    o.preset = path;
    std::wstring err;
    if (OverlayCreateChain(o, err)) {
        if (old) g_libra.d3d11_filter_chain_free(&old);
        o.frame = 0;
    } else {
        o.chain = old;                                   // не получилось - остаётся прежний пресет
        o.preset = prev;
        PostOverlayError(err);
    }
}

// скриншот из потока оверлея: исходный кадр игры или кадр после шейдеров
static void OverlayCapture(Overlay& o, bool withShader) {
    ShotData* sd = new ShotData();
    bool ok = false;
    if (withShader) {                                    // кадр после шейдеров (до Present)
        ComPtr<ID3D11Texture2D> bb;
        if (SUCCEEDED(o.swap->GetBuffer(0, IID_PPV_ARGS(&bb))))
            ok = ReadbackTexture(o.dev.Get(), o.ctx.Get(), bb.Get(), *sd) && !IsBlankShot(*sd);
    }
    if (!ok)                                             // исходный кадр игры (он же запасной вариант)
        ok = ReadbackTexture(o.dev.Get(), o.ctx.Get(), o.srcTex.Get(), *sd) && !IsBlankShot(*sd);
    if (!ok || !g_hwnd) {
        delete sd;
        PostOverlayError(TR(kBlankShotMsg));
        return;
    }
    sd->gameId = g_capReqGame;
    PostMessageW(g_hwnd, WM_SHOT_READY, 0, (LPARAM)sd);
}

// --- окна процесса игры: если окно игры пересоздали (заставка -> основное окно) или появилось большее ---
struct OvFindCtx { DWORD pid; HWND best; long long area; };

static BOOL CALLBACK OvFindEnumProc(HWND h, LPARAM lp) {
    OvFindCtx* c = (OvFindCtx*)lp;
    if (!IsWindowVisible(h) || IsIconic(h) || GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    DWORD wpid = 0;
    GetWindowThreadProcessId(h, &wpid);
    if (wpid != c->pid) return TRUE;
    RECT cr;
    if (!GetClientRect(h, &cr) || cr.right < 400 || cr.bottom < 300) return TRUE;
    long long a = (long long)cr.right * cr.bottom;
    if (a > c->area) { c->best = h; c->area = a; }
    return TRUE;
}

static HWND OvFindBestWindow(DWORD pid) {
    OvFindCtx c = { pid, nullptr, 0 };
    EnumWindows(OvFindEnumProc, (LPARAM)&c);
    return c.best;
}

static long long OvClientArea(HWND h) {
    RECT cr;
    if (!h || !IsWindow(h) || !GetClientRect(h, &cr)) return 0;
    return (long long)cr.right * cr.bottom;
}

static void OverlayThread(HWND target, std::wstring preset, int srcMode) {
    Overlay o;
    o.target = target;
    g_ovTarget = target;
    o.preset = preset;
    o.srcMode = srcMode;
    std::wstring err;
    DWORD tpid = 0;
    GetWindowThreadProcessId(target, &tpid);

    o.wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                            WS_EX_TOOLWINDOW,
                            L"GLShaderOverlay", L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, g_hInst, nullptr);
    bool ok = o.wnd != nullptr;
    if (!ok) err = TR(L"Не удалось создать окно оверлея.");
    if (ok) {
        SetLayeredWindowAttributes(o.wnd, 0, 255, LWA_ALPHA);
        if (!SetWindowDisplayAffinity(o.wnd, WDA_EXCLUDEFROMCAPTURE)) {
            ok = false;
            err = TR(L"Для шейдеров нужна Windows 10 версии 2004 (20H1) или новее.");
        }
    }
    if (ok) ok = OverlayInitGpu(o, err);
    if (ok) ok = OverlayCreateChain(o, err);
    Log(L"Оверлей: поток запущен, GPU и цепочка шейдеров %ls", ok ? L"готовы" : L"НЕ готовы");

    bool wasVisible = false, havePresented = false, haveImage = false;
    bool dim = false;                                   // окно оверлея показано почти прозрачным (см. «прогрев» ниже)
    bool lastShow = false, loggedFrame = false, loggedPresent = false;
    int showLogs = 0;
    RECT lastCrop = {};
    DWORD lastTop = 0, noImageSince = 0, lastKick = 0, lastScan = GetTickCount(), lostSince = 0, shownAt = 0;

    auto switchTarget = [&](HWND nw, const wchar_t* why) {
        Log(L"Оверлей: цель сменена на окно 0x%p (%ls)", (void*)nw, why);
        o.target = nw;
        g_ovTarget = nw;
        g_capWnd = nw;                                  // скриншоты берутся с настоящего окна игры
        GetWindowThreadProcessId(nw, &tpid);
        lastCrop = RECT();
        haveImage = false;
        noImageSince = 0;
        lostSince = 0;
    };
    // игра «на переднем плане»: её окно или другое окно того же процесса (у многих игр фокус у отдельного окна)
    auto isGameFg = [&](HWND fg) -> bool {
        if (!fg) return false;
        if (fg == o.target || fg == o.wnd || fg == g_edWnd.load()) return true;
        DWORD fpid = 0;
        GetWindowThreadProcessId(fg, &fpid);
        return fpid && fpid == tpid && fpid != GetCurrentProcessId();
    };

    while (ok && !g_ovStop) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!IsWindow(o.target)) {                       // окно игры закрыли или пересоздали
            DWORD tn = GetTickCount();
            if (!lostSince) { lostSince = tn; Log(L"Оверлей: окно игры исчезло, ищу другое окно процесса"); }
            HWND nw = tpid ? OvFindBestWindow(tpid) : nullptr;
            if (nw) {
                switchTarget(nw, TR(L"прежнее окно закрыто"));
            } else if (tn - lostSince > 5000) {
                Log(L"Оверлей: окно игры не найдено, завершаю");
                break;
            } else {
                if (wasVisible) { ShowWindow(o.wnd, SW_HIDE); wasVisible = false; }
                Sleep(150);
                continue;
            }
        } else {
            lostSince = 0;
        }
        if (g_ovReload.exchange(false)) {                // редактор шейдеров выбрал другой пресет
            std::wstring np;
            {
                std::lock_guard<std::mutex> lk(g_ovReloadMutex);
                np = g_ovReloadPath;
            }
            OverlayReloadPreset(o, np);
        }

        DWORD now = GetTickCount();
        if (now - lastScan > 1500 && tpid && !IsIconic(o.target) && IsWindowVisible(o.target)) {
            lastScan = now;                              // появилось окно заметно больше текущего? значит настоящее окно игры - оно
            HWND bw = OvFindBestWindow(tpid);
            if (bw && bw != o.target && OvClientArea(bw) > OvClientArea(o.target) * 13 / 10)
                switchTarget(bw, TR(L"найдено окно побольше"));
        }

        HWND fg = GetForegroundWindow();
        bool show = !IsIconic(o.target) && IsWindowVisible(o.target) && isGameFg(fg);
        if (show != lastShow) {
            lastShow = show;
            if (showLogs++ < 200) {
                wchar_t fcls[64] = {};
                DWORD fpid = 0;
                if (fg) { GetClassNameW(fg, fcls, ARRAYSIZE(fcls)); GetWindowThreadProcessId(fg, &fpid); }
                Log(L"Оверлей: %ls (свёрнуто: %ls, видимо: %ls, активное окно 0x%p «%ls» процесс %lu, процесс игры %lu)",
                    show ? L"условия показа выполнены" : L"условия показа НЕ выполнены",
                    IsIconic(o.target) ? L"да" : L"нет", IsWindowVisible(o.target) ? L"да" : L"нет", (void*)fg, fcls,
                    (unsigned long)fpid, (unsigned long)tpid);
            }
        }
        if (!show) {
            g_capRequest = 0;
            noImageSince = 0;
            if (wasVisible) { ShowWindow(o.wnd, SW_HIDE); wasVisible = false; }
            Sleep(80);
            continue;
        }

        HMONITOR mon = MonitorFromWindow(o.target, MONITOR_DEFAULTTONEAREST);
        if (mon != o.mon) {                              // окно перенесли на другой монитор
            OverlayReleaseGpu(o);
            if (!OverlayInitGpu(o, err) || !OverlayCreateChain(o, err)) { ok = false; break; }
            lastCrop = RECT();
            haveImage = false;
        }
        RECT crop;
        if (!OverlayComputeCrop(o, crop)) {
            if (wasVisible) { ShowWindow(o.wnd, SW_HIDE); wasVisible = false; }
            Sleep(80);
            continue;
        }
        if (!EqualRect(&crop, &lastCrop)) {
            int pw = o.curW, ph = o.curH;
            if (!OverlayResize(o, crop, err)) { ok = false; break; }
            if (o.curW != pw || o.curH != ph) {         // размер окна изменился: исходное разрешение определяем заново
                o.detN = 1;
                o.detOffX = o.detOffY = 0;
                o.detDone = false;
                o.candCount = 0;
                OverlayUpdateSource(o);
            }
            lastCrop = crop;
            haveImage = false;
        }
        now = GetTickCount();
        if (now - lastTop > 1000) {                       // держать оверлей поверх игры
            OverlayRaise(o.wnd);
            lastTop = now;
        }
        if (haveImage) noImageSince = 0;
        else if (!noImageSince) noImageSince = now;

        if (!wasVisible) {
            if (havePresented) {                          // кадр уже выводился раньше: вернуть окно как было
                SetLayeredWindowAttributes(o.wnd, 0, 255, LWA_ALPHA);
                dim = false;
                ShowWindow(o.wnd, SW_SHOWNOACTIVATE);
                OverlayRaise(o.wnd);
                wasVisible = true;
                shownAt = now;
            } else if (o.swap) {
                // «Прогрев»: пока нет ни одного кадра, окно показывается почти прозрачным (1/255, глазом не видно).
                // Если игра идёт в полноэкранном режиме без композиции (independent flip), Windows не выдаёт кадры
                // захвата, а окно оверлея показывалось только после первого кадра - получался замкнутый круг,
                // который разрывало лишь сворачивание и разворачивание игры. Окно поверх игры заставляет DWM
                // снова собирать картинку, кадры пойдут, и оверлей станет полностью видимым.
                SetLayeredWindowAttributes(o.wnd, 0, 1, LWA_ALPHA);
                dim = true;
                ShowWindow(o.wnd, SW_SHOWNOACTIVATE);
                OverlayRaise(o.wnd);
                wasVisible = true;
                shownAt = now;
                Log(L"Оверлей: «прогрев» - окно показано почти прозрачным, жду первый кадр");
            }
        }

        DXGI_OUTDUPL_FRAME_INFO fi = {};
        ComPtr<IDXGIResource> res;
        HRESULT hr = o.dup->AcquireNextFrame(33, &fi, &res);
        bool gotFrame = false;
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            // нового кадра нет; если картинки нет вообще (например, игра стоит на паузе) - пересоздаём захват:
            // свежий захват сразу отдаёт текущее изображение экрана
            DWORD tn = GetTickCount();
            if (!haveImage && noImageSince && tn - noImageSince > 700 && tn - lastKick > 1500) {
                lastKick = tn;
                Log(L"Оверлей: кадров нет уже %lu мс, пересоздаю захват экрана", (unsigned long)(tn - noImageSince));
                OverlayReleaseGpu(o);
                if (!OverlayInitGpu(o, err) || !OverlayCreateChain(o, err)) { ok = false; break; }
                lastCrop = RECT();
                haveImage = false;
                continue;
            }
        } else if (hr == DXGI_ERROR_ACCESS_LOST) {              // смена разрешения, UAC и т.п.
            Log(L"Оверлей: захват экрана потерян (смена режима), пересоздаю");
            OverlayReleaseGpu(o);
            if (!OverlayInitGpu(o, err) || !OverlayCreateChain(o, err)) { ok = false; break; }
            lastCrop = RECT();
            haveImage = false;
            continue;
        } else if (FAILED(hr)) {
            err = HrText(TR(L"Сбой захвата экрана"), hr);
            ok = false;
            break;
        } else {
            if (!haveImage || fi.LastPresentTime.QuadPart != 0) {      // кадры, где менялся только курсор, пропускаем
                ComPtr<ID3D11Texture2D> desk;
                res.As(&desk);
                D3D11_BOX box = { (UINT)(crop.left - o.monRect.left), (UINT)(crop.top - o.monRect.top), 0,
                                  (UINT)(crop.right - o.monRect.left), (UINT)(crop.bottom - o.monRect.top), 1 };
                o.ctx->CopySubresourceRegion(o.srcTex.Get(), 0, 0, 0, 0, desk.Get(), 0, &box);
                haveImage = true;
                gotFrame = true;
                if (!loggedFrame) {
                    loggedFrame = true;
                    Log(L"Оверлей: первый кадр захвата получен (%lu мс после показа окна)",
                        (unsigned long)(shownAt ? GetTickCount() - shownAt : 0));
                }
            }
            o.dup->ReleaseFrame();
        }
        int capReq = g_capRequest.load();                       // запрошен скриншот?
        if (!gotFrame && !(capReq && haveImage)) continue;

        if (o.srcMode == 0 && haveImage) {                    // «Авто»: игра увеличена в целое число раз?
            DWORD tn = GetTickCount();
            if (tn - o.lastDetect > (o.detDone ? 4000u : 700u)) OverlayDetect(o);
        }
        if (!OverlayRunChain(o)) { err = TR(L"Ошибка при применении шейдеров (кадр не отрисован)."); ok = false; break; }
        if (capReq) {
            g_capRequest = 0;
            OverlayCapture(o, capReq == 2);                     // кадр до Present: после шейдеров или исходный
        }
        o.swap->Present(0, 0);
        havePresented = true;
        if (!loggedPresent) { loggedPresent = true; Log(L"Оверлей: первый кадр с шейдером выведен"); }
        if (dim) {                                              // кадр готов: оверлей становится полностью видимым
            SetLayeredWindowAttributes(o.wnd, 0, 255, LWA_ALPHA);
            dim = false;
        }
        if (!wasVisible) { ShowWindow(o.wnd, SW_SHOWNOACTIVATE); OverlayRaise(o.wnd); wasVisible = true; }
    }

    if (!ok && !err.empty() && !g_ovStop) PostOverlayError(err);
    Log(L"Оверлей: поток завершён (%ls)", (ok || g_ovStop) ? L"штатно" : err.c_str());
    OverlayReleaseGpu(o);
    if (o.wnd) DestroyWindow(o.wnd);
    g_ovTarget = nullptr;
    g_capRequest = 0;
    g_ovActive = false;
}
#endif  // HAVE_LIBRASHADER

// ============================================================================
//  Хук внутри процесса игры (как у ReShade, но без ReShade)
//
//  Лаунчер внедряет GameHook64.dll (или GameHook32.dll для 32-битных игр) в процесс игры.
//  DLL перехватывает Present у DXGI и применяет шейдер librashader прямо к заднему буферу
//  игры - поэтому работает и в "настоящем" эксклюзивном полноэкранном режиме.
//  Связь с DLL: именованный блок памяти Local\GLHookCtl_<pid> (см. HookShared.h).
//  Поддерживается Direct3D 11. Для остальных игр (Direct3D 9, OpenGL, Vulkan, D3D12) сам хук ничего
//  не делает, и лаунчер автоматически включает прежний способ - окно-оверлей поверх игры.
// ============================================================================
struct HookSession {
    DWORD pid = 0;
    HANDLE proc = nullptr;
    HANDLE map = nullptr;            // дескриптор блока общей памяти: пока он открыт, живёт ИМЯ блока, по которому его находит DLL
    GlhControl* ctl = nullptr;       // вид отображения намеренно не закрывается до выхода: так ссылки в потоках всегда живы
    bool injected = false;
};
static HookSession g_hs;
static std::mutex g_hsMutex;

static std::wstring HookDllPath(bool is32) {
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    const wchar_t* name = is32 ? L"GameHook32.dll" : L"GameHook64.dll";
    std::wstring a = g_dataDir + L"\\" + name, b = FileDir(exe) + L"\\" + name;
    if (FileExists(a)) return a;
    if (FileExists(b)) return b;
    return L"";
}

static bool HkReadFile(const std::wstring& p, std::vector<BYTE>& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 64ll * 1024 * 1024) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    DWORD rd = 0;
    bool ok = ReadFile(h, out.data(), (DWORD)out.size(), &rd, nullptr) && rd == out.size();
    CloseHandle(h);
    return ok;
}

// RVA экспортируемой функции в 32-битном PE-файле (читаем файл с диска, в свой процесс он не загружается)
static uint32_t HkPe32Export(const std::vector<BYTE>& f, const char* name) {
    if (f.size() < sizeof(IMAGE_DOS_HEADER)) return 0;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)f.data();
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    if ((size_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > f.size()) return 0;
    const IMAGE_NT_HEADERS32* nt = (const IMAGE_NT_HEADERS32*)(f.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return 0;
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    const WORD ns = nt->FileHeader.NumberOfSections;
    auto rva2off = [&](uint32_t rva) -> size_t {
        for (WORD i = 0; i < ns; ++i) {
            uint32_t va = sec[i].VirtualAddress;
            uint32_t sz = sec[i].Misc.VirtualSize > sec[i].SizeOfRawData ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
            if (rva >= va && rva < va + sz) return (size_t)sec[i].PointerToRawData + (rva - va);
        }
        return (size_t)-1;
    };
    const IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dd.VirtualAddress) return 0;
    size_t eo = rva2off(dd.VirtualAddress);
    if (eo == (size_t)-1 || eo + sizeof(IMAGE_EXPORT_DIRECTORY) > f.size()) return 0;
    const IMAGE_EXPORT_DIRECTORY* ex = (const IMAGE_EXPORT_DIRECTORY*)(f.data() + eo);
    size_t no = rva2off(ex->AddressOfNames), oo = rva2off(ex->AddressOfNameOrdinals), fo = rva2off(ex->AddressOfFunctions);
    if (no == (size_t)-1 || oo == (size_t)-1 || fo == (size_t)-1) return 0;
    for (DWORD i = 0; i < ex->NumberOfNames; ++i) {
        if (no + (size_t)i * 4 + 4 > f.size() || oo + (size_t)i * 2 + 2 > f.size()) return 0;
        uint32_t nrva = *(const uint32_t*)(f.data() + no + (size_t)i * 4);
        size_t nof = rva2off(nrva);
        if (nof == (size_t)-1 || nof >= f.size()) continue;
        if (strncmp((const char*)(f.data() + nof), name, 64) == 0) {
            uint16_t ord = *(const uint16_t*)(f.data() + oo + (size_t)i * 2);
            if (fo + (size_t)ord * 4 + 4 > f.size()) return 0;
            return *(const uint32_t*)(f.data() + fo + (size_t)ord * 4);
        }
    }
    return 0;
}

// адрес LoadLibraryW внутри 32-битной игры: база 32-битного kernel32 в её процессе + RVA из SysWOW64\kernel32.dll
static uint64_t HkRemoteLoadLibraryW32(HANDLE proc) {
    HMODULE mods[1024];
    DWORD needed = 0;
    if (!EnumProcessModulesEx(proc, mods, sizeof(mods), &needed, LIST_MODULES_32BIT)) return 0;
    uint64_t base = 0;
    DWORD cnt = needed / sizeof(HMODULE);
    if (cnt > 1024) cnt = 1024;
    for (DWORD i = 0; i < cnt; ++i) {
        wchar_t nm[MAX_PATH];
        if (!GetModuleFileNameExW(proc, mods[i], nm, ARRAYSIZE(nm))) continue;
        const wchar_t* b = wcsrchr(nm, L'\\');
        b = b ? b + 1 : nm;
        if (_wcsicmp(b, L"kernel32.dll") == 0) { base = (uint64_t)(uintptr_t)mods[i]; break; }
    }
    if (!base) return 0;
    wchar_t sysw[MAX_PATH] = {};
    if (!GetSystemWow64DirectoryW(sysw, ARRAYSIZE(sysw))) return 0;
    std::vector<BYTE> file;
    if (!HkReadFile(std::wstring(sysw) + L"\\kernel32.dll", file)) return 0;
    uint32_t rva = HkPe32Export(file, "LoadLibraryW");
    return rva ? base + rva : 0;
}

static bool HkProcIs32Bit(HANDLE h) {
    BOOL wow = FALSE;
    return IsWow64Process(h, &wow) && wow;
}

// классическое внедрение: удалённый поток вызывает LoadLibraryW(путь к DLL)
static bool HkInjectDll(HANDLE proc, bool is32, const std::wstring& dllPath, std::wstring& err) {
    wchar_t eb[200];
    size_t bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    LPVOID remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        swprintf_s(eb, TR(L"VirtualAllocEx не удалось (ошибка %lu)"), GetLastError());
        err = eb;
        return false;
    }
    bool ok = false, threadDone = false;
    if (!WriteProcessMemory(proc, remote, dllPath.c_str(), bytes, nullptr)) {
        swprintf_s(eb, TR(L"WriteProcessMemory не удалось (ошибка %lu)"), GetLastError());
        err = eb;
        threadDone = true;
    } else {
        LPTHREAD_START_ROUTINE fn = nullptr;
        if (is32) fn = (LPTHREAD_START_ROUTINE)(uintptr_t)HkRemoteLoadLibraryW32(proc);
        else fn = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
        if (!fn) {
            err = TR(L"не найден адрес LoadLibraryW в процессе игры");
            threadDone = true;
        } else {
            HANDLE th = CreateRemoteThread(proc, nullptr, 0, fn, remote, 0, nullptr);
            if (!th) {
                swprintf_s(eb, TR(L"CreateRemoteThread не удалось (ошибка %lu): защита игры или нет прав"), GetLastError());
                err = eb;
                threadDone = true;
            } else {
                DWORD w = WaitForSingleObject(th, 8000);
                DWORD code = 0;
                GetExitCodeThread(th, &code);
                CloseHandle(th);
                if (w == WAIT_OBJECT_0) {
                    threadDone = true;
                    ok = code != 0;
                    if (!ok) err = TR(L"LoadLibrary в процессе игры вернул ошибку (DLL не загрузилась: нет зависимостей или блокирует защита игры)");
                } else {
                    err = TR(L"поток внедрения не завершился за 8 секунд");
                }
            }
        }
    }
    if (threadDone) VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
    return ok;
}

// блок общей памяти для процесса игры (создаётся до внедрения). Вызывать под g_hsMutex.
static bool HkOpenSessionLocked(DWORD pid, std::wstring& err) {
    if (g_hs.pid == pid && g_hs.ctl) {
        if (WaitForSingleObject(g_hs.proc, 0) == WAIT_TIMEOUT) return true;      // та же игра ещё жива
    }
    if (g_hs.proc) CloseHandle(g_hs.proc);
    if (g_hs.map) CloseHandle(g_hs.map);            // DLL в прежней игре уже открыла свой дескриптор
    g_hs = HookSession();

    HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                  PROCESS_VM_WRITE | PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
    if (!proc) {
        wchar_t eb[260];
        swprintf_s(eb, TR(L"нет доступа к процессу игры (ошибка %lu). Если игра запущена от имени администратора, "
                       L"запустите от имени администратора и лаунчер"), GetLastError());
        err = eb;
        return false;
    }
    SECURITY_DESCRIPTOR sd;
    InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE);                         // доступ без ограничений
    SECURITY_ATTRIBUTES sa = { sizeof(sa), &sd, FALSE };
    wchar_t name[64];
    GlhCtlName(name, ARRAYSIZE(name), pid);
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(GlhControl), name);
    bool existed = map && GetLastError() == ERROR_ALREADY_EXISTS;
    GlhControl* c = map ? (GlhControl*)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(GlhControl)) : nullptr;
    if (!c) {
        if (map) CloseHandle(map);
        CloseHandle(proc);
        err = TR(L"не удалось создать блок общей памяти");
        return false;
    }
    bool alive = existed && c->magic == GLH_MAGIC && c->version == GLH_VERSION && c->state != GLH_ST_NONE;
    if (!alive) {
        ZeroMemory(c, sizeof(*c));
        c->magic = GLH_MAGIC;
        c->version = GLH_VERSION;
    }
    c->launcherPid = GetCurrentProcessId();
    wcsncpy_s(c->dataDir, ARRAYSIZE(c->dataDir), g_dataDir.c_str(), _TRUNCATE);
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    wcsncpy_s(c->exeDir, ARRAYSIZE(c->exeDir), FileDir(exe).c_str(), _TRUNCATE);
    g_hs.pid = pid;
    g_hs.proc = proc;
    g_hs.map = map;                                                               // НЕ закрывать: иначе пропадёт имя блока
    g_hs.ctl = c;
    g_hs.injected = alive;                                                        // хук уже сидит в игре с прошлого раза
    if (alive) Log(L"Хук: DLL уже загружена в процесс %lu, использую её", (unsigned long)pid);
    return true;
}

// сессия + внедрение DLL, если её ещё нет. Вызывать под g_hsMutex.
static GlhControl* HkEnsureInjectedLocked(DWORD pid, std::wstring& err) {
#ifndef _WIN64
    (void)pid;
    err = TR(L"хук работает только в 64-битной сборке лаунчера");
    return nullptr;
#else
    if (!HkOpenSessionLocked(pid, err)) return nullptr;
    if (!g_hs.injected) {
        bool is32 = HkProcIs32Bit(g_hs.proc);
        std::wstring dll = HookDllPath(is32);
        if (dll.empty()) {
            err = is32 ? TR(L"не найден GameHook32.dll (нужен для 32-битных игр)") : TR(L"не найден GameHook64.dll");
            return nullptr;
        }
        Log(L"Хук: внедряю %ls в процесс %lu (%ls)", dll.c_str(), (unsigned long)pid, is32 ? L"32 бита" : L"64 бита");
        if (!HkInjectDll(g_hs.proc, is32, dll, err)) return nullptr;
        g_hs.injected = true;
    }
    return g_hs.ctl;
#endif
}

static std::wstring HkStatusText(GlhControl* c) {
    wchar_t buf[321] = {};
    wcsncpy_s(buf, ARRAYSIZE(buf), c->status, _TRUNCATE);
    return buf;
}

static void HkApply(GlhControl* c, const std::wstring& preset, int srcMode, bool enable) {
    wcsncpy_s(c->preset, ARRAYSIZE(c->preset), preset.c_str(), _TRUNCATE);
    InterlockedExchange(&c->srcMode, srcMode);
    if (enable && c->state == GLH_ST_UNSUPPORTED) InterlockedExchange(&c->state, GLH_ST_HOOKED);
    MemoryBarrier();
    InterlockedIncrement(&c->cfgGen);
    InterlockedExchange(&c->enabled, enable ? 1 : 0);
}

static void HkDisable(GlhControl* c) {
    InterlockedExchange(&c->enabled, 0);
    InterlockedIncrement(&c->cfgGen);
}

static const wchar_t* HkApiName(LONG api) {
    switch (api) {
    case GLH_API_D3D11: return L"Direct3D 11";
    case GLH_API_D3D9: return L"Direct3D 9";
    case GLH_API_D3D12: return L"Direct3D 12";
    case GLH_API_OPENGL: return L"OpenGL";
    case GLH_API_VULKAN: return L"Vulkan";
    default: return TR(L"неизвестный API");
    }
}

// 0 - шейдер работал внутри игры и штатно остановлен; 1 - хук для этой игры недоступен (why - причина)
static int HookRunImpl(HWND target, GlhControl* c, HANDLE proc, const std::wstring& preset, int srcMode,
                       std::wstring& why) {
    {   // DLL должна отозваться: открыть блок общей памяти и выставить состояние
        DWORD tw = GetTickCount();
        while (c->state == GLH_ST_NONE) {
            if (g_ovStop) return 0;
            if (WaitForSingleObject(proc, 0) != WAIT_TIMEOUT) return 0;
            if (GetTickCount() - tw > 3000) {
                why = TR(L"DLL хука внедрена в игру, но не ответила (не открыла блок общей памяти). "
                      L"Закройте игру и запустите её заново из лаунчера");
                return 1;
            }
            Sleep(30);
        }
    }
    LONG errSeq0 = c->errSeq;
    HkApply(c, preset, srcMode, true);

    const DWORD tStart = GetTickCount();
    DWORD t0 = tStart;
    for (;;) {                                                    // ждём первый кадр с шейдером
        if (g_ovStop) { HkDisable(c); return 0; }
        if (WaitForSingleObject(proc, 0) != WAIT_TIMEOUT) { Log(L"Хук: игра завершилась"); return 0; }
        if (c->shaderOk) break;
        LONG st = c->state;
        if (st == GLH_ST_FAILED || st == GLH_ST_UNSUPPORTED) {
            why = HkStatusText(c);
            if (why.empty()) why = TR(L"хук отказался работать с этой игрой");
            HkDisable(c);
            return 1;
        }
        if (c->errSeq != errSeq0) {                               // ошибка пресета: показать и не искать запасной способ
            std::wstring m = HkStatusText(c);
            HkDisable(c);
            PostOverlayError(m);
            return 0;
        }
        DWORD now = GetTickCount();
        if (IsIconic(target)) t0 = now;                           // свёрнутая игра кадры не выводит: не считаем это отказом
        if (c->busy && now - tStart < 90000) t0 = now;            // хук компилирует шейдеры (кадр "висит"): не отказ
        if (now - t0 > 7000) {
            why = HkStatusText(c);
            if (why.empty())
                why = TR(L"за 7 секунд игра не вывела ни одного кадра через Direct3D 11 "
                      L"(вероятно, Direct3D 9, OpenGL, Vulkan или Direct3D 12 - внутри игры эти API пока не поддерживаются)");
            wchar_t dg[128];
            swprintf_s(dg, TR(L" [состояние хука: %ld, кадров DXGI: %ld]"), (long)c->state, (long)c->presents);
            why += dg;
            HkDisable(c);
            return 1;
        }
        Sleep(50);
    }
    Log(L"Хук: шейдер работает внутри игры (%ls, кадр %ldx%ld, %ls)", HkApiName(c->api), (long)c->bbW, (long)c->bbH,
        c->fullscreen ? L"эксклюзивный полноэкранный режим" : L"оконный режим");

    LONG lastErr = c->errSeq;
    while (!g_ovStop) {                                           // наблюдаем: смена пресета, ошибки, выход игры
        if (WaitForSingleObject(proc, 0) != WAIT_TIMEOUT) { Log(L"Хук: игра завершилась"); break; }
        if (g_ovReload.exchange(false)) {
            std::wstring np;
            {
                std::lock_guard<std::mutex> lk(g_ovReloadMutex);
                np = g_ovReloadPath;
            }
            HkApply(c, np, srcMode, true);
        }
        if (c->errSeq != lastErr) {
            lastErr = c->errSeq;
            PostOverlayError(HkStatusText(c));
        }
        if (c->state == GLH_ST_FAILED) {
            PostOverlayError(HkStatusText(c));
            break;
        }
        Sleep(60);
    }
    HkDisable(c);
    return 0;
}

static int HookRun(HWND target, const std::wstring& preset, int srcMode, std::wstring& why) {
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (!pid || pid == GetCurrentProcessId()) { why = TR(L"не удалось определить процесс игры"); return 1; }
    GlhControl* c = nullptr;
    HANDLE proc = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_hsMutex);
        c = HkEnsureInjectedLocked(pid, why);
        if (c && !DuplicateHandle(GetCurrentProcess(), g_hs.proc, GetCurrentProcess(), &proc, SYNCHRONIZE, FALSE, 0)) {
            c = nullptr;
            why = TR(L"не удалось продублировать дескриптор процесса игры");
        }
    }
    if (!c) return 1;
    int r = HookRunImpl(target, c, proc, preset, srcMode, why);
    CloseHandle(proc);
    return r;
}

// хук подключён к процессу pid и видит кадры Direct3D 11
static bool HookReadyForPid(DWORD pid) {
    std::lock_guard<std::mutex> lk(g_hsMutex);
    if (!g_hs.ctl || g_hs.pid != pid || !g_hs.injected) return false;
    if (WaitForSingleObject(g_hs.proc, 0) != WAIT_TIMEOUT) return false;
    LONG st = g_hs.ctl->state;
    return st == GLH_ST_ACTIVE || (st == GLH_ST_HOOKED && g_hs.ctl->presents > 0);
}

// скриншот через хук: работает и в эксклюзивном полноэкранном режиме
static void HookCaptureThread(int mode, std::wstring gameId, DWORD pid, bool inject, std::wstring fallbackErr) {
    GlhControl* c = nullptr;
    std::wstring err;
    bool fresh = false;
    {
        std::lock_guard<std::mutex> lk(g_hsMutex);
        bool ready = g_hs.ctl && g_hs.pid == pid && g_hs.injected && WaitForSingleObject(g_hs.proc, 0) == WAIT_TIMEOUT;
        if (ready) c = g_hs.ctl;
        else if (inject) {
            c = HkEnsureInjectedLocked(pid, err);
            fresh = c != nullptr;
        }
    }
    if (!c) {
        Log(L"Хук: снимок невозможен: %ls", err.c_str());
        PostUiError(fallbackErr.empty() ? (TR(L"Не удалось снять кадр через хук: ") + err) : fallbackErr);
        return;
    }
    DWORD limit = fresh ? 6000 : 3000;                           // только что внедрённому хуку нужно время дойти до Present
    DWORD t0 = GetTickCount();
    LONG seq = InterlockedIncrement(&c->capSeq);
    InterlockedExchange(&c->capReq, mode);
    while (c->capDone != seq && GetTickCount() - t0 < limit) Sleep(15);
    if (c->capDone != seq) {
        InterlockedExchange(&c->capReq, 0);
        Log(L"Хук: снимок не получен за %lu мс", (unsigned long)limit);
        PostUiError(fallbackErr.empty()
                        ? TR(L"Игра не вывела кадр через Direct3D 11 за отведённое время: хук не смог снять скриншот.")
                        : fallbackErr);
        return;
    }
    if (!c->capOk) {
        std::wstring m = HkStatusText(c);
        PostUiError(m.empty() ? TR(L"Хук не смог снять кадр.") : m);
        return;
    }
    wchar_t nm[97] = {};
    wcsncpy_s(nm, ARRAYSIZE(nm), c->capMap, _TRUNCATE);
    int w = c->capW, h = c->capH;
    HANDLE fm = OpenFileMappingW(FILE_MAP_READ, FALSE, nm);
    if (!fm || w <= 0 || h <= 0) {
        if (fm) CloseHandle(fm);
        PostUiError(TR(L"Не удалось получить кадр от хука."));
        return;
    }
    size_t bytes = (size_t)w * h * 4;
    const BYTE* v = (const BYTE*)MapViewOfFile(fm, FILE_MAP_READ, 0, 0, bytes);
    if (!v) {
        CloseHandle(fm);
        PostUiError(TR(L"Не удалось прочитать кадр от хука."));
        return;
    }
    ShotData* sd = new ShotData();
    sd->w = w;
    sd->h = h;
    sd->px.assign(v, v + bytes);
    sd->gameId = gameId;
    UnmapViewOfFile(v);
    CloseHandle(fm);
    if (g_hwnd) PostMessageW(g_hwnd, WM_SHOT_READY, 0, (LPARAM)sd);
    else delete sd;
}

static void HookCaptureAsync(int mode, const std::wstring& gameId, DWORD pid, bool inject,
                             const std::wstring& fallbackErr) {
    std::thread(HookCaptureThread, mode, gameId, pid, inject, fallbackErr).detach();
}

// при выходе из лаунчера шейдер в игре выключается (сама DLL остаётся в игре до её закрытия, но ничего не делает)
static void HookShutdownAll() {
    std::lock_guard<std::mutex> lk(g_hsMutex);
    if (g_hs.ctl) HkDisable(g_hs.ctl);
}

// --- запуск / остановка оверлея ---
static void StopOverlayLocked() {
    if (g_ovThread.joinable()) {
        Log(L"Оверлей: остановка");
        g_ovStop = true;
        g_ovThread.join();
    }
    g_ovStop = false;
    g_ovActive = false;
}

static void StopOverlay() {
    std::lock_guard<std::mutex> lk(g_ovMutex);
    StopOverlayLocked();
}

static std::wstring ShaderBackendStatusBase() {
#if HAVE_LIBRASHADER
    if (EnsureLibra())
        return TR(L"librashader.dll загружен: шейдеры RetroArch (.slangp) доступны. "
               L"Горячая клавиша Ctrl+Alt+S включает и выключает шейдер для текущего окна.");
    return TR(L"Не найден librashader.dll. Положите его рядом с GameLauncher.exe или в папку launcher_data.");
#else
    return TR(L"Поддержка шейдеров не включена: добавьте librashader.h и librashader_ld.h рядом с "
           L"GameLauncher.cpp и пересоберите проект (см. инструкцию в начале файла).");
#endif
}

static std::wstring ShaderBackendStatus() {
    std::wstring s = ShaderBackendStatusBase();
    bool d64 = !HookDllPath(false).empty(), d32 = !HookDllPath(true).empty();
    s += TR(L"\nХук внутри игры (эксклюзивный полный экран, Direct3D 11): ");
    s += d64 ? TR(L"GameHook64.dll найден") : TR(L"GameHook64.dll НЕ найден");
    s += d32 ? TR(L"; GameHook32.dll найден.") : TR(L"; GameHook32.dll не найден (нужен только для 32-битных игр).");
    return s;
}

// поток шейдера: сначала хук внутри игры, при невозможности (или по настройке) - окно-оверлей
static void ShaderThread(HWND target, std::wstring preset, int srcMode) {
    g_ovTarget = target;
    if (g_shaderMode != 2) {
        std::wstring why;
        int r = HookRun(target, preset, srcMode, why);
        if (r == 0) {
            g_ovTarget = nullptr;
            g_capRequest = 0;
            g_ovActive = false;
            return;
        }
        Log(L"Хук недоступен для этой игры: %ls", why.c_str());
        if (g_shaderMode == 1 && !g_ovStop) {
            PostOverlayError(TR(L"Способ «только внутри игры» не сработал:\n\n") + why +
                             TR(L"\n\nВ «Настройках» можно выбрать способ «авто»: тогда для таких игр шейдер будет "
                             L"накладываться окном поверх игры."));
        }
        if (g_shaderMode == 1 || g_ovStop) {
            g_ovTarget = nullptr;
            g_ovActive = false;
            return;
        }
        Log(L"Включаю запасной способ: окно-оверлей поверх игры");
    }
#if HAVE_LIBRASHADER
    if (!EnsureLibra()) {
        PostOverlayError(ShaderBackendStatus());
        g_ovTarget = nullptr;
        g_ovActive = false;
        return;
    }
    OverlayThread(target, preset, srcMode);                // прежний способ; сам сбрасывает g_ovActive
#else
    PostOverlayError(ShaderBackendStatus());
    g_ovTarget = nullptr;
    g_ovActive = false;
#endif
}

static void StartOverlay(HWND target, const std::wstring& preset, int srcMode) {
    srcMode = IMax(0, IMin(srcMode, (int)ARRAYSIZE(kShaderSrcNames) - 1));
    std::lock_guard<std::mutex> lk(g_ovMutex);
    StopOverlayLocked();
    if (g_quitting) return;
    g_ovLastPreset = preset;
    g_ovLastSrc = srcMode;
    Log(L"Оверлей: запуск, окно 0x%p, пресет %ls, источник %d, способ %d", (void*)target, preset.c_str(), srcMode,
        g_shaderMode);
    if (!FileExists(preset)) { PostOverlayError(TR(L"Файл пресета шейдера не найден:\n") + preset); return; }
    g_ovStop = false;
    g_ovActive = true;
    g_ovThread = std::thread(ShaderThread, target, preset, srcMode);
}

// --- поиск окна запущенной игры ---
struct FinderArgs {
    DWORD pid = 0;
    std::wstring gameDir;
    std::wstring preset;                 // пусто = шейдер не нужен, только запомнить окно
    int srcMode = 0;                     // источник для шейдера (общий или свой у игры)
    bool useBaseline = false;            // игра запущена косвенно (Steam и т.п.): ищем новое окно
    std::set<HWND> baseline;
};

static bool ProcessInDir(DWORD pid, const std::wstring& dir) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t buf[MAX_PATH * 2];
    DWORD len = ARRAYSIZE(buf);
    bool ok = QueryFullProcessImageNameW(h, 0, buf, &len) != FALSE;
    CloseHandle(h);
    if (!ok) return false;
    size_t n = dir.size();
    return len > n && _wcsnicmp(buf, dir.c_str(), n) == 0 && buf[n] == L'\\';
}

struct FindCtx {
    DWORD pid;
    std::wstring dir;
    HWND best;
    long long bestArea;
    const std::set<HWND>* baseline;
};

static BOOL CALLBACK FindEnumProc(HWND h, LPARAM lp) {
    FindCtx* c = (FindCtx*)lp;
    if (!IsWindowVisible(h) || IsIconic(h) || GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    DWORD wpid = 0;
    GetWindowThreadProcessId(h, &wpid);
    if (wpid == GetCurrentProcessId()) return TRUE;
    RECT cr;
    if (!GetClientRect(h, &cr) || cr.right < 400 || cr.bottom < 300) return TRUE;
    bool mine = (c->pid && wpid == c->pid) || (!c->dir.empty() && ProcessInDir(wpid, c->dir)) ||
                (c->baseline && !c->baseline->count(h));
    if (!mine) return TRUE;
    long long area = (long long)cr.right * cr.bottom;
    if (area > c->bestArea) { c->best = h; c->bestArea = area; }
    return TRUE;
}

static BOOL CALLBACK BaselineEnumProc(HWND h, LPARAM lp) {
    if (IsWindowVisible(h)) ((std::set<HWND>*)lp)->insert(h);
    return TRUE;
}

static void FinderThread(FinderArgs a) {
    DWORD start = GetTickCount();
    while (GetTickCount() - start < 90000 && !g_quitting) {
        FindCtx c = { a.pid, a.gameDir, nullptr, 0, a.useBaseline ? &a.baseline : nullptr };
        EnumWindows(FindEnumProc, (LPARAM)&c);
        if (c.best) {
            g_capWnd = c.best;                           // окно игры для скриншотов
            if (!a.preset.empty()) {
                Sleep(1500);                             // дать игре дорисовать первое окно
                if (IsWindow(c.best)) StartOverlay(c.best, a.preset, a.srcMode);
            }
            return;
        }
        Sleep(500);
    }
    if (!g_quitting && !a.preset.empty())
        PostOverlayError(TR(L"Не удалось найти окно игры, чтобы наложить шейдер.\n\nКогда игра запустится, "
                         L"переключитесь на неё и нажмите Ctrl+Alt+S."));
}

static std::wstring ResolveShortcut(const std::wstring& lnk) {
    std::wstring out;
    ComPtr<IShellLinkW> sl;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) {
        ComPtr<IPersistFile> pf;
        if (SUCCEEDED(sl.As(&pf)) && SUCCEEDED(pf->Load(lnk.c_str(), STGM_READ))) {
            wchar_t path[MAX_PATH * 2] = {};
            if (SUCCEEDED(sl->GetPath(path, ARRAYSIZE(path), nullptr, SLGP_RAWPATH))) out = path;
        }
    }
    return out;
}

// Ctrl+Alt+S: включить / выключить шейдер для окна, которое сейчас активно
static void ToggleShaderOnForeground() {
    if (g_ovActive) { StopOverlay(); return; }
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (!fg || pid == GetCurrentProcessId()) {
        Warn(TR(L"Переключитесь на окно игры и нажмите Ctrl+Alt+S."));
        return;
    }
    Game* g = FindGame(g_curGameId);
    std::wstring preset = (g && !g->shader.empty()) ? g->shader : g_defaultShader;
    if (preset.empty()) {
        Warn(TR(L"Не выбран пресет шейдера.\nУкажите его в свойствах игры или задайте пресет по умолчанию в «Настройках»."));
        return;
    }
    if (g && !CapBelongs(fg)) {                      // игра запущена не из лаунчера: привязываем скриншоты к выбранной
        g_capGameId = g->id;
        g_capPid = 0;
        g_capDir.clear();
    }
    g_capWnd = fg;
    StartOverlay(fg, preset, (g && g->ownSrc) ? g->srcMode : g_shaderSrc);
}

// ----------------------------------------------------------------------------
//  Горячая клавиша скриншота
//  Клавиатурный хук срабатывает только когда активно окно запущенной из лаунчера игры,
//  поэтому Print Screen в остальных программах работает как обычно.
// ----------------------------------------------------------------------------
static bool CapBelongs(HWND fg) {
    if (!fg || g_capGameId.empty()) return false;
    if (fg == g_capWnd.load()) return true;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return false;
    if (g_capPid && pid == g_capPid) return true;
    return !g_capDir.empty() && ProcessInDir(pid, g_capDir);
}

static void DoCapture() {
    if (!g_capEnabled || g_capGameId.empty()) return;
    HWND fg = GetForegroundWindow();
    if (!fg || !CapBelongs(fg)) return;
    if (!FindGame(g_capGameId)) return;

    DWORD fgPid = 0;
    GetWindowThreadProcessId(fg, &fgPid);
    if (g_shaderMode != 2 && fgPid && HookReadyForPid(fgPid)) {   // хук внутри игры: снимок работает и в эксклюзивном режиме
        HookCaptureAsync(g_capWithShader ? 2 : 1, g_capGameId, fgPid, false, L"");
        return;
    }
    HWND ovTarget = g_ovTarget.load();
    if (g_ovActive && ovTarget && (ovTarget == fg || CapBelongs(ovTarget))) {   // шейдер включён: кадр снимет поток оверлея
        g_capReqGame = g_capGameId;
        g_capRequest = g_capWithShader ? 2 : 1;
        return;
    }
    ShotData* sd = new ShotData();                            // шейдера нет: снимаем окно игры напрямую
    std::wstring err;
    if (!OneShotCapture(fg, *sd, err)) {
        delete sd;
        if (g_shaderMode != 2 && fgPid && fgPid != GetCurrentProcessId()) {   // обычный захват не вышел (например, эксклюзивный режим)
            Log(L"Скриншот: обычный захват не получился, пробую через хук внутри игры");
            HookCaptureAsync(1, g_capGameId, fgPid, true, err);
            return;
        }
        PostUiError(err);
        return;
    }
    sd->gameId = g_capGameId;
    OnShotReady(sd);
}

static HHOOK g_kbHook = nullptr;

static LRESULT CALLBACK KbHookProc(int code, WPARAM w, LPARAM l) {
    static bool s_pressed = false;
    if (code == HC_ACTION && g_capEnabled) {
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
        if (k->vkCode == g_capKey && !(k->flags & LLKHF_INJECTED)) {
            UINT mods = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) ? MOD_CONTROL : 0) |
                        ((GetAsyncKeyState(VK_MENU) & 0x8000) ? MOD_ALT : 0) |
                        ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? MOD_SHIFT : 0);
            bool down = (w == WM_KEYDOWN || w == WM_SYSKEYDOWN);
            if ((mods == g_capMods || s_pressed) && CapBelongs(GetForegroundWindow())) {
                // Print Screen у некоторых систем приходит только как «отпускание» - обрабатываем оба случая
                if (down) {
                    if (!s_pressed) { s_pressed = true; PostMessageW(g_hwnd, WM_CAPTURE_KEY, 0, 0); }
                } else {
                    if (!s_pressed) PostMessageW(g_hwnd, WM_CAPTURE_KEY, 0, 0);
                    s_pressed = false;
                }
                return 1;                                     // клавиша нужна только нам
            }
            if (!down) s_pressed = false;
        }
    }
    if (code == HC_ACTION && !g_edWnd.load()) {                // клавиша вызова редактора шейдеров
        static bool s_edPressed = false;
        const KBDLLHOOKSTRUCT* k = (const KBDLLHOOKSTRUCT*)l;
        if (k->vkCode == g_edKey && !(k->flags & LLKHF_INJECTED)) {
            UINT mods = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) ? MOD_CONTROL : 0) |
                        ((GetAsyncKeyState(VK_MENU) & 0x8000) ? MOD_ALT : 0) |
                        ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? MOD_SHIFT : 0);
            bool down = (w == WM_KEYDOWN || w == WM_SYSKEYDOWN);
            HWND fg = GetForegroundWindow();
            bool inGame = fg && (CapBelongs(fg) || (g_ovActive && g_ovTarget.load() == fg));
            if (inGame && (mods == g_edMods || s_edPressed)) {
                if (down) {
                    if (!s_edPressed) { s_edPressed = true; PostMessageW(g_hwnd, WM_OPEN_EDITOR, 0, (LPARAM)fg); }
                } else {
                    s_edPressed = false;
                }
                return 1;
            }
            if (!down) s_edPressed = false;
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

static void InstallCaptureHook() {
    if (!g_kbHook) g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, KbHookProc, GetModuleHandleW(nullptr), 0);
}

static void RemoveCaptureHook() {
    if (g_kbHook) { UnhookWindowsHookEx(g_kbHook); g_kbHook = nullptr; }
}

// ============================================================================
//  Редактор шейдеров (как в RetroArch)
//  - вкладка «Пресеты»: список .slangp, применить к оверлею / редактировать / добавить в начало или в конец цепочки
//  - вкладка «Цепочка»: выбранные пресеты по порядку, проходы шейдеров
//  - вкладка «Параметры»: все #pragma parameter из шейдеров цепочки, ползунок и ввод значения
//  - «Сохранить» / «Сохранить как…» пишут один .slangp со всей цепочкой и сразу применяют его к оверлею
//  Список цепочки живёт только пока открыт редактор: после закрытия он очищается.
// ============================================================================

// ---------- чтение и запись .slangp ----------
struct SPreset {
    struct Pass { std::wstring path; std::map<std::string, std::string> kv; };
    struct Tex { std::string name; std::wstring path; std::map<std::string, std::string> kv; };
    std::vector<Pass> passes;
    std::vector<Tex> textures;
    std::map<std::string, float> params;               // переопределения параметров
};

struct SParam {
    std::string name, desc;
    float init = 0, minv = 0, maxv = 1, step = 0.01f;
};

static std::string TrimA(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

static std::wstring ResolvePathW(const std::wstring& baseDir, std::wstring rel) {
    for (auto& c : rel) if (c == L'/') c = L'\\';
    bool abs = (rel.size() >= 2 && rel[1] == L':') || (rel.size() >= 2 && rel[0] == L'\\' && rel[1] == L'\\');
    std::wstring full = abs ? rel : baseDir + L"\\" + rel;
    wchar_t buf[MAX_PATH * 2] = {};
    if (PathCanonicalizeW(buf, full.c_str())) return buf;
    return full;
}

static std::string StripBom(std::string t) {
    if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF)
        t.erase(0, 3);
    return t;
}

static bool SlangpLoadKeys(const std::wstring& path, std::map<std::string, std::string>& keys, int depth) {
    if (depth > 8) return false;
    std::string text = StripBom(ReadAllBytes(path));
    if (text.empty()) return false;
    std::wstring dir = FileDir(path);
    std::map<std::string, std::string> local;
    std::vector<std::wstring> refs;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string line = TrimA(text.substr(pos, e - pos));
        pos = e + 1;
        if (line.empty()) continue;
        if (line[0] == '#') {
            if (line.compare(0, 10, "#reference") == 0) {          // #reference "другой.slangp"
                size_t q1 = line.find('"'), q2 = line.rfind('"');
                std::string r = (q1 != std::string::npos && q2 > q1) ? line.substr(q1 + 1, q2 - q1 - 1)
                                                                      : TrimA(line.substr(10));
                refs.push_back(ResolvePathW(dir, Utf8ToW(r)));
            }
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = TrimA(line.substr(0, eq)), v = TrimA(line.substr(eq + 1));
        if (!v.empty() && v[0] == '"') {
            size_t q = v.find('"', 1);
            v = q != std::string::npos ? v.substr(1, q - 1) : v.substr(1);
        } else {
            size_t h = v.find('#');
            if (h != std::string::npos) v = TrimA(v.substr(0, h));
        }
        local[k] = v;
    }
    for (const auto& r : refs) SlangpLoadKeys(r, keys, depth + 1);   // сначала то, на что ссылается пресет
    for (auto& kv : local)                                           // пути шейдеров -> абсолютные
        if (kv.first.size() > 6 && kv.first.compare(0, 6, "shader") == 0 && isdigit((unsigned char)kv.first[6]))
            kv.second = WToUtf8(ResolvePathW(dir, Utf8ToW(kv.second)));
    auto it = local.find("textures");
    if (it != local.end()) {                                         // пути текстур -> абсолютные
        const std::string names = it->second;
        size_t p0 = 0;
        while (p0 <= names.size()) {
            size_t sc = names.find(';', p0);
            if (sc == std::string::npos) sc = names.size();
            std::string n = TrimA(names.substr(p0, sc - p0));
            if (!n.empty()) {
                auto t = local.find(n);
                if (t != local.end()) t->second = WToUtf8(ResolvePathW(dir, Utf8ToW(t->second)));
            }
            p0 = sc + 1;
        }
    }
    for (const auto& kv : local) keys[kv.first] = kv.second;
    return true;
}

static bool LoadSPreset(const std::wstring& path, SPreset& out) {
    std::map<std::string, std::string> keys;
    if (!SlangpLoadKeys(path, keys, 0)) return false;
    int n = atoi(keys["shaders"].c_str());
    static const char* const kPassKeys[] = { "filter_linear", "wrap_mode", "mipmap_input", "alias",
        "float_framebuffer", "srgb_framebuffer", "scale_type", "scale_type_x", "scale_type_y", "scale",
        "scale_x", "scale_y", "frame_count_mod" };
    std::set<std::string> used;
    used.insert("shaders");
    used.insert("textures");
    for (int i = 0; i < n; ++i) {
        std::string sk = "shader" + std::to_string(i);
        auto it = keys.find(sk);
        if (it == keys.end()) continue;
        used.insert(sk);
        SPreset::Pass ps;
        ps.path = Utf8ToW(it->second);
        for (const char* b : kPassKeys) {
            std::string k = std::string(b) + std::to_string(i);
            auto f = keys.find(k);
            if (f != keys.end()) { ps.kv[b] = f->second; used.insert(k); }
        }
        out.passes.push_back(ps);
    }
    auto tit = keys.find("textures");
    if (tit != keys.end()) {
        const std::string names = tit->second;
        size_t p0 = 0;
        while (p0 <= names.size()) {
            size_t sc = names.find(';', p0);
            if (sc == std::string::npos) sc = names.size();
            std::string nm = TrimA(names.substr(p0, sc - p0));
            if (!nm.empty() && keys.count(nm)) {
                SPreset::Tex t;
                t.name = nm;
                t.path = Utf8ToW(keys[nm]);
                used.insert(nm);
                static const char* const kSuf[] = { "_linear", "_wrap_mode", "_mipmap" };
                for (const char* sf : kSuf) {
                    auto f = keys.find(nm + sf);
                    if (f != keys.end()) { t.kv[sf] = f->second; used.insert(nm + sf); }
                }
                out.textures.push_back(t);
            }
            p0 = sc + 1;
        }
    }
    for (const auto& kv : keys) {                                   // всё остальное числовое - параметры
        if (used.count(kv.first)) continue;
        char* endp = nullptr;
        double v = strtod(kv.second.c_str(), &endp);
        if (endp != kv.second.c_str() && *endp == 0) out.params[kv.first] = (float)v;
    }
    return !out.passes.empty();
}

static std::string RelPathForSave(const std::wstring& target, const std::wstring& baseDir, bool relative) {
    std::wstring out = target;
    if (relative && !baseDir.empty()) {
        wchar_t buf[MAX_PATH * 2] = {};
        if (PathRelativePathToW(buf, baseDir.c_str(), FILE_ATTRIBUTE_DIRECTORY, target.c_str(), FILE_ATTRIBUTE_NORMAL))
            out = buf;
    }
    for (auto& c : out) if (c == L'\\') c = L'/';
    return WToUtf8(out);
}

static std::string FloatA(float v) {
    char b[64];
    snprintf(b, sizeof(b), "%.6f", (double)v);
    return b;
}

static std::string WriteSPresetText(const SPreset& sp, const std::wstring& baseDir, bool relative,
                                    const std::vector<std::pair<std::string, float>>& params) {
    std::string o = "shaders = " + std::to_string(sp.passes.size()) + "\n\n";
    for (size_t i = 0; i < sp.passes.size(); ++i) {
        std::string idx = std::to_string(i);
        o += "shader" + idx + " = \"" + RelPathForSave(sp.passes[i].path, baseDir, relative) + "\"\n";
        for (const auto& kv : sp.passes[i].kv) {
            bool quote = kv.first == "alias";
            o += kv.first + idx + " = " + (quote ? "\"" : "") + kv.second + (quote ? "\"" : "") + "\n";
        }
        o += "\n";
    }
    if (!sp.textures.empty()) {
        std::string names;
        for (const auto& t : sp.textures) names += (names.empty() ? "" : ";") + t.name;
        o += "textures = \"" + names + "\"\n";
        for (const auto& t : sp.textures) {
            o += t.name + " = \"" + RelPathForSave(t.path, baseDir, relative) + "\"\n";
            for (const auto& kv : t.kv) o += t.name + kv.first + " = " + kv.second + "\n";
        }
        o += "\n";
    }
    for (const auto& p : params) o += p.first + " = " + FloatA(p.second) + "\n";
    return o;
}

// ---------- параметры шейдеров (#pragma parameter) ----------
static void ScanParamsFile(const std::wstring& file, std::vector<SParam>& out, std::set<std::string>& names,
                           std::set<std::wstring>& visited, int depth) {
    if (depth > 10) return;
    std::wstring key = LowerW(file);
    if (visited.count(key)) return;
    visited.insert(key);
    std::string text = ReadAllBytes(file);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string line = TrimA(text.substr(pos, e - pos));
        pos = e + 1;
        if (line.compare(0, 8, "#include") == 0) {
            size_t q1 = line.find('"'), q2 = line.rfind('"');
            if (q1 != std::string::npos && q2 > q1)
                ScanParamsFile(ResolvePathW(FileDir(file), Utf8ToW(line.substr(q1 + 1, q2 - q1 - 1))), out, names,
                               visited, depth + 1);
        } else if (line.compare(0, 17, "#pragma parameter") == 0) {
            const char* p = line.c_str() + 17;
            while (*p == ' ' || *p == '\t') ++p;
            const char* ns = p;
            while (*p && *p != ' ' && *p != '\t') ++p;
            SParam sp;
            sp.name.assign(ns, p - ns);
            while (*p == ' ' || *p == '\t') ++p;
            if (*p == '"') {
                ++p;
                const char* ds = p;
                while (*p && *p != '"') ++p;
                sp.desc.assign(ds, p - ds);
                if (*p == '"') ++p;
            }
            char* en = nullptr;
            sp.init = strtof(p, &en);
            if (en == p) continue;
            p = en;
            sp.minv = strtof(p, &en);
            if (en == p) continue;
            p = en;
            sp.maxv = strtof(p, &en);
            if (en == p) continue;
            p = en;
            sp.step = strtof(p, &en);
            if (en == p || sp.step <= 0.0f) sp.step = (sp.maxv - sp.minv) / 100.0f;
            if (sp.step <= 0.0f) sp.step = 0.01f;
            if (!sp.name.empty() && !names.count(sp.name)) {
                names.insert(sp.name);
                out.push_back(sp);
            }
        }
    }
}

// ---------- состояние редактора ----------
struct EdEntry { std::wstring path; int seq; };

static std::vector<EdEntry> g_edChain;                       // выбранные пресеты по порядку в цепочке
static int g_edSeq = 0;                                      // счётчик выбора (хронология)
static std::wstring g_edTargetFile;                          // файл, открытый для редактирования
static SPreset g_edMerged;                                   // собранная цепочка
static std::vector<SParam> g_edParams;
static std::map<std::string, float> g_edPresetVals, g_edUser;   // значения из пресетов / правки пользователя
static std::vector<std::pair<std::wstring, std::wstring>> g_edAll;   // найденные пресеты: (показ, путь)
static std::vector<int> g_edShown;                           // какие из них видны с учётом поиска
static std::wstring g_edStatus;
static int g_edTab = 0;
static bool g_edWaitKey = false;
static const UINT_PTR kEdApplyTimer = 1;

enum {
    ID_E_TAB1 = 700, ID_E_TAB2, ID_E_TAB3, ID_E_TAB4, ID_E_SAVE, ID_E_SAVEAS, ID_E_APPLY, ID_E_CLOSE, ID_E_KEY,
    ID_E_STATUS, ID_E_FIND, ID_E_FOLDER, ID_E_BROWSE, ID_E_PLIST, ID_E_P_APPLY, ID_E_P_EDIT, ID_E_P_PRE, ID_E_P_APP,
    ID_E_CLIST, ID_E_C_DEL, ID_E_C_UP, ID_E_C_DOWN, ID_E_C_CLR, ID_E_PASSLIST,
    ID_E_PFIND, ID_E_PARLIST, ID_E_TRACK, ID_E_VALUE, ID_E_PM, ID_E_PP, ID_E_PRESET1, ID_E_PRESETALL, ID_E_LBL,
    ID_E_O_FONT, ID_E_O_SIZE, ID_E_O_TEXT, ID_E_O_BG, ID_E_O_LINE, ID_E_O_PADX, ID_E_O_PADY, ID_E_O_RESET
};

struct EdUi {
    HWND tab[4] = {}, bSave = nullptr, bSaveAs = nullptr, bApply = nullptr, bClose = nullptr, bKey = nullptr,
         status = nullptr;
    HWND lblFind = nullptr, find = nullptr, bFolder = nullptr, bBrowse = nullptr, pList = nullptr,
         bPApply = nullptr, bPEdit = nullptr, bPPre = nullptr, bPApp = nullptr;
    HWND cList = nullptr, bCDel = nullptr, bCUp = nullptr, bCDown = nullptr, bCClr = nullptr, lblPass = nullptr,
         passList = nullptr;
    HWND lblPF = nullptr, pf = nullptr, parList = nullptr, track = nullptr, value = nullptr, bMinus = nullptr,
         bPlus = nullptr, bPReset = nullptr, bPResetAll = nullptr, hint = nullptr;
    // вкладка «Вид»: настройки только редактора шейдеров
    HWND lblFont = nullptr, cFont = nullptr, lblSize = nullptr, cSize = nullptr, bOText = nullptr, bOBg = nullptr,
         bOLine = nullptr, lblPadX = nullptr, tPadX = nullptr, vPadX = nullptr, lblPadY = nullptr, tPadY = nullptr,
         vPadY = nullptr, bOReset = nullptr, oHint = nullptr;
    std::vector<HWND> group[4];
};
static EdUi g_ed;

static void EdSetStatus(const std::wstring& t) {
    g_edStatus = t;
    if (g_ed.status) SetWindowTextW(g_ed.status, t.c_str());
}

static float EdValue(const SParam& p) {
    auto u = g_edUser.find(p.name);
    if (u != g_edUser.end()) return u->second;
    auto v = g_edPresetVals.find(p.name);
    if (v != g_edPresetVals.end()) return v->second;
    return p.init;
}

static std::wstring FloatText(float v) {
    wchar_t b[48];
    swprintf_s(b, L"%.4f", (double)v);
    std::wstring s = b;
    while (!s.empty() && s.back() == L'0') s.pop_back();
    if (!s.empty() && s.back() == L'.') s.pop_back();
    return s.empty() ? L"0" : s;
}

// собрать цепочку: проходы и текстуры по порядку, параметры из пресетов и из шейдеров
static void EdRebuild() {
    g_edMerged = SPreset();
    g_edPresetVals.clear();
    g_edParams.clear();
    std::wstring errs;
    for (const auto& e : g_edChain) {
        SPreset sp;
        if (!LoadSPreset(e.path, sp)) { errs += TR(L" Не удалось прочитать: ") + FileName(e.path) + L"."; continue; }
        for (const auto& ps : sp.passes) g_edMerged.passes.push_back(ps);
        for (const auto& t : sp.textures) {
            bool replaced = false;
            for (auto& x : g_edMerged.textures)
                if (x.name == t.name) { x = t; replaced = true; }
            if (!replaced) g_edMerged.textures.push_back(t);
        }
        for (const auto& kv : sp.params) g_edPresetVals[kv.first] = kv.second;
    }
    std::set<std::string> names;
    std::set<std::wstring> visited;
    for (const auto& ps : g_edMerged.passes) ScanParamsFile(ps.path, g_edParams, names, visited, 0);
    if (!errs.empty()) EdSetStatus(errs);
}

static bool EdWritePresetFile(const std::wstring& path, bool relative) {
    if (g_edMerged.passes.empty()) return false;
    std::vector<std::pair<std::string, float>> params;
    std::set<std::string> known;
    for (const auto& p : g_edParams) known.insert(p.name);
    for (const auto& kv : g_edPresetVals)
        if (!known.count(kv.first)) params.push_back(kv);               // неизвестные параметры сохраняем как были
    for (const auto& p : g_edParams) {
        float v = EdValue(p);
        if (fabsf(v - p.init) > 1e-6f) params.push_back(std::make_pair(p.name, v));
    }
    std::string text = WriteSPresetText(g_edMerged, FileDir(path), relative, params);
    WriteFileAtomic(path, Utf8ToW(text));
    return FileExists(path);
}

// ---------- применение к оверлею ----------
static void ApplyPresetToOverlay(const std::wstring& path) {
    if (g_edWnd.load()) {                                   // редактор открыт: оверлей выключен совсем, пресет включится при закрытии
        if (g_edTarget && IsWindow(g_edTarget)) {
            g_edPending = path;
            Log(L"Редактор: пресет выбран для игры (включится при закрытии): %ls", path.c_str());
        } else {
            EdSetStatus(TR(L"Нет запущенной игры: пресет сохранён, выберите его в свойствах игры, чтобы он применялся при запуске."));
        }
        return;
    }
    if (g_ovActive) {                                       // оверлей работает: перезагружаем цепочку на лету
        {
            std::lock_guard<std::mutex> lk(g_ovReloadMutex);
            g_ovReloadPath = path;
        }
        g_ovLastPreset = path;
        g_ovReload = true;
        return;
    }
    HWND t = g_edTarget;
    if (t && IsWindow(t)) {                                 // оверлея ещё нет: запускаем его на окне игры
        Game* g = FindGame(g_capGameId);
        StartOverlay(t, path, (g && g->ownSrc) ? g->srcMode : g_shaderSrc);
        return;
    }
    EdSetStatus(TR(L"Нет запущенной игры: пресет сохранён, выберите его в свойствах игры, чтобы он применялся при запуске."));
}

static std::wstring EdApplyNote() {
    return (g_edTarget && IsWindow(g_edTarget)) ? TR(L"в игре шейдер включится при закрытии редактора")
                                                : TR(L"игра не запущена, шейдер не применён");
}

static void EdApplyLive() {
    if (g_edMerged.passes.empty()) return;
    std::wstring live = g_dataDir + L"\\_live.slangp";
    if (!EdWritePresetFile(live, false)) { EdSetStatus(TR(L"Не удалось записать временный пресет.")); return; }
    ApplyPresetToOverlay(live);
}

// ---------- списки ----------
static void LvAdd(HWND lv, int row, const std::vector<std::wstring>& cols, LPARAM param) {
    LVITEMW it = {};
    it.mask = LVIF_TEXT | LVIF_PARAM;
    it.iItem = row;
    it.lParam = param;
    it.pszText = const_cast<LPWSTR>(cols[0].c_str());
    ListView_InsertItem(lv, &it);
    for (size_t i = 1; i < cols.size(); ++i)
        ListView_SetItemText(lv, row, (int)i, const_cast<LPWSTR>(cols[i].c_str()));
}

// ---------- вид окон редактора (свои шрифт, цвета, отступы; остальные окна лаунчера не затрагиваются) ----------
static void EdLayout();

static HFONT g_edFont = nullptr;                    // шрифт редактора
static int g_edFontH = 16;                          // высота текста (px)
static int g_edPtEff = 9;                           // размер шрифта редактора в pt (с учётом «как у лаунчера»)
static HBRUSH g_edBrBg = nullptr;                   // фон таблиц

static COLORREF EdTextColor() { return g_edTextClr != kNoColor ? g_edTextClr : g_th.text; }
static COLORREF EdBgColor() { return g_edBgClr != kNoColor ? g_edBgClr : g_th.panel; }
static COLORREF EdLineColor() {
    if (g_edLineClr != kNoColor) return g_edLineClr;
    return g_themeMode == 0 ? RGB(62, 62, 62) : RGB(215, 215, 215);          // мягкие линии вместо белых
}
static int EFS(int v) { return MulDiv(S(v), IMax(g_edPtEff, 9), 9); }

static const int kEdColCount[4] = { 1, 4, 3, 6 };           // столбцов в таблицах: пресеты, цепочка, проходы, параметры
static const int kEdTableTab[4] = { 0, 1, 1, 2 };           // на какой вкладке каждая таблица

static HWND EdTableHwnd(int t) {
    HWND a[4] = { g_ed.pList, g_ed.cList, g_ed.passList, g_ed.parList };
    return a[t];
}

// создаёт шрифт редактора; возвращает старый шрифт (его удаляют после применения нового)
static HFONT EdBuildFont() {
    std::wstring name = g_edFontName.empty() ? g_fontName : g_edFontName;
    int pt = g_edFontPt > 0 ? g_edFontPt : g_fontPt;
    g_edPtEff = pt;
    LOGFONTW lf = {};
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfWeight = FW_NORMAL;
    wcsncpy_s(lf.lfFaceName, name.c_str(), _TRUNCATE);
    lf.lfHeight = -MulDiv(pt, g_dpi, 72);
    HFONT nf = CreateFontIndirectW(&lf);
    HDC dc = GetDC(nullptr);
    TEXTMETRICW tm = {};
    HGDIOBJ o = SelectObject(dc, nf);
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(nullptr, dc);
    g_edFontH = tm.tmHeight;
    HFONT old = g_edFont;
    g_edFont = nf;
    return old;
}

static void EdRebuildBrush() {
    if (g_edBrBg) DeleteObject(g_edBrBg);
    g_edBrBg = CreateSolidBrush(EdBgColor());
}

static BOOL CALLBACK EdSetFontProc(HWND h, LPARAM) {
    SendMessageW(h, WM_SETFONT, (WPARAM)g_edFont, FALSE);
    return TRUE;
}

// высота строк таблицы = высота текста + отступы сверху и снизу (через пустой список иконок нужной высоты)
static void EdApplyRowHeight(HWND lv) {
    int rowH = IMax(g_edFontH + 2 * S(g_edPadY), g_edFontH + 2);
    HIMAGELIST il = ImageList_Create(1, rowH, ILC_COLOR32, 1, 1);
    HIMAGELIST old = ListView_SetImageList(lv, il, LVSIL_SMALL);
    if (old) ImageList_Destroy(old);
}

static void EdApplyLook() {
    HWND h = g_edWnd.load();
    if (!h) return;
    HFONT old = EdBuildFont();
    EdRebuildBrush();
    EnumChildWindows(h, EdSetFontProc, 0);
    for (int t = 0; t < 4; ++t) {
        HWND lv = EdTableHwnd(t);
        if (!lv) continue;
        ListView_SetBkColor(lv, EdBgColor());
        ListView_SetTextBkColor(lv, EdBgColor());
        ListView_SetTextColor(lv, EdTextColor());
        EdApplyRowHeight(lv);
    }
    if (old) DeleteObject(old);
    EdLayout();
    RedrawWindow(h, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

// рамка вокруг элемента (1 px снаружи) цветом линий редактора
static void EdFrame(HWND parent, HWND c, HDC dc) { DrawFocusFrame(parent, c, dc, EdLineColor()); }

static void EdDrawButton(const DRAWITEMSTRUCT* d, COLORREF face, bool leftAlign) {
    HDC dc = d->hDC;
    RECT rc = d->rcItem;
    bool down = (d->itemState & ODS_SELECTED) != 0;
    bool dis = (d->itemState & ODS_DISABLED) != 0;
    FillRect(dc, &rc, g_brBg);
    bool custom = face != kNoColor;
    COLORREF f = custom ? face : (down ? g_th.btnDown : g_th.btn);
    HBRUSH br = CreateSolidBrush(f);
    bool focus = (d->itemState & ODS_FOCUS) != 0;
    COLORREF fcol = focus ? g_th.sel : EdLineColor();
    if (focus && f == g_th.sel) fcol = g_th.selText;             // активная вкладка залита цветом выделения - рамка контрастная
    HPEN pen = CreatePen(PS_SOLID, focus ? IMax(2, S(2)) : 1, fcol);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, S(6), S(6));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
    std::wstring t = GetText(d->hwndItem);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, dis ? g_th.hint : (custom ? Contrast(f) : EdTextColor()));
    HGDIOBJ of = SelectObject(dc, g_edFont);
    RECT tr = rc;
    tr.left += S(8);
    tr.right -= S(8);
    DrawTextW(dc, t.c_str(), -1, &tr,
              (leftAlign ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

static LRESULT EdCtlColor(UINT msg, HDC dc, HWND ctl) {
    wchar_t cls[16] = {};
    GetClassNameW(ctl, cls, 16);
    bool isEdit = lstrcmpiW(cls, L"Edit") == 0;
    bool panel = (msg != WM_CTLCOLORSTATIC) || isEdit;
    bool dim = !IsWindowEnabled(ctl) || GetDlgCtrlID(ctl) == ID_HINT;
    SetBkColor(dc, panel ? EdBgColor() : g_th.bg);
    SetTextColor(dc, dim ? g_th.hint : EdTextColor());
    return (LRESULT)(panel ? g_edBrBg : g_brBg);
}

// заголовок таблицы рисуем сами: тёмный фон и тонкие линии вместо белых полос
static LRESULT CALLBACK EdHeaderProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH bg = CreateSolidBrush(EdBgColor());
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        HGDIOBJ of = SelectObject(dc, g_edFont ? g_edFont : g_font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, EdTextColor());
        HBRUSH lb = CreateSolidBrush(EdLineColor());
        int n = Header_GetItemCount(h);
        for (int i = 0; i < n; ++i) {
            RECT ir = {};
            Header_GetItemRect(h, i, &ir);
            wchar_t buf[256] = {};
            HDITEMW hi = {};
            hi.mask = HDI_TEXT;
            hi.pszText = buf;
            hi.cchTextMax = 255;
            Header_GetItem(h, i, &hi);
            RECT tr = ir;
            tr.left += S(g_edPadX);
            tr.right -= S(g_edPadX);
            DrawTextW(dc, buf, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            RECT v = { ir.right - 1, ir.top, ir.right, ir.bottom };
            FillRect(dc, &v, lb);
        }
        RECT b = { rc.left, rc.bottom - 1, rc.right, rc.bottom };
        FillRect(dc, &b, lb);
        DeleteObject(lb);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, EdHeaderProc, id);
    return DefSubclassProc(h, m, w, l);
}

// ячейки таблиц рисуем сами: свои цвета фона, текста, линий и отступы текста
static LRESULT EdListCustomDraw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        HWND lv = cd->nmcd.hdr.hwndFrom;
        int item = (int)cd->nmcd.dwItemSpec, sub = cd->iSubItem;
        HDC dc = cd->nmcd.hdc;
        RECT rc = {};
        ListView_GetSubItemRect(lv, item, sub, sub == 0 ? LVIR_LABEL : LVIR_BOUNDS, &rc);
        bool sel = (ListView_GetItemState(lv, item, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        HBRUSH br = CreateSolidBrush(sel ? g_th.sel : EdBgColor());
        FillRect(dc, &rc, br);
        DeleteObject(br);
        wchar_t text[512] = {};
        ListView_GetItemText(lv, item, sub, text, ARRAYSIZE(text));
        RECT tr = rc;
        tr.left += S(g_edPadX);
        tr.right -= S(g_edPadX);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, sel ? g_th.selText : EdTextColor());
        HGDIOBJ of = SelectObject(dc, g_edFont ? g_edFont : g_font);
        DrawTextW(dc, text, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, of);
        HBRUSH lb = CreateSolidBrush(EdLineColor());
        RECT v = { rc.right - 1, rc.top, rc.right, rc.bottom };
        FillRect(dc, &v, lb);
        RECT b = { rc.left, rc.bottom - 1, rc.right, rc.bottom };
        FillRect(dc, &b, lb);
        DeleteObject(lb);
        return CDRF_SKIPDEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}

// ширины столбцов: сохранённые пользователем или по умолчанию
static void EdApplyColumns(int t, bool defaults) {
    HWND lv = EdTableHwnd(t);
    if (!lv) return;
    RECT rc;
    GetClientRect(lv, &rc);
    int tw = IMax((int)rc.right, 300);
    int def[6] = {};
    switch (t) {
    case 0: def[0] = tw - GetSystemMetrics(SM_CXVSCROLL) - 6; break;
    case 1:
        def[0] = EFS(70); def[1] = EFS(420); def[2] = EFS(260);
        def[3] = IMax(tw - def[0] - def[1] - def[2] - 40, EFS(200));
        break;
    case 2:
        def[0] = EFS(70); def[1] = EFS(420);
        def[2] = IMax(tw - def[0] - def[1] - 40, EFS(200));
        break;
    case 3:
        def[0] = EFS(260); def[2] = EFS(110); def[3] = EFS(110); def[4] = EFS(90); def[5] = EFS(90);
        def[1] = IMax(tw - def[0] - def[2] - def[3] - def[4] - def[5] - 40, EFS(200));
        break;
    }
    for (int c = 0; c < kEdColCount[t]; ++c) {
        int w = (!defaults && g_edColW[t][c] > 0) ? S(g_edColW[t][c]) : def[c];
        ListView_SetColumnWidth(lv, c, IMax(w, S(30)));
    }
}

// все настройки таблиц сохраняются при закрытии редактора
static void EdSaveLayout() {
    for (int t = 0; t < 4; ++t) {
        HWND lv = EdTableHwnd(t);
        if (!lv) continue;
        for (int c = 0; c < kEdColCount[t]; ++c) {
            int w = ListView_GetColumnWidth(lv, c);
            if (w > 0) g_edColW[t][c] = MulDiv(w, 96, g_dpi);
        }
    }
    SettingsSave();
}

static void EdSyncPadLabels() {
    wchar_t b[32];
    swprintf_s(b, L"%d px", g_edPadX);
    SetWindowTextW(g_ed.vPadX, b);
    swprintf_s(b, L"%d px", g_edPadY);
    SetWindowTextW(g_ed.vPadY, b);
}

// привести элементы вкладки «Вид» в соответствие с текущими настройками
static void EdSyncOptionControls() {
    std::wstring name = g_edFontName.empty() ? g_fontName : g_edFontName;
    int cnt = (int)SendMessageW(g_ed.cFont, CB_GETCOUNT, 0, 0), sel = -1;
    for (int i = 0; i < cnt; ++i) {
        wchar_t buf[128] = {};
        SendMessageW(g_ed.cFont, CB_GETLBTEXT, i, (LPARAM)buf);
        if (lstrcmpiW(buf, name.c_str()) == 0) { sel = i; break; }
    }
    if (sel < 0) {
        SendMessageW(g_ed.cFont, CB_INSERTSTRING, 0, (LPARAM)name.c_str());
        sel = 0;
    }
    SendMessageW(g_ed.cFont, CB_SETCURSEL, sel, 0);
    int pt = g_edFontPt > 0 ? g_edFontPt : g_fontPt;
    int ssel = 0, best = 1000;
    for (int i = 0; i < (int)ARRAYSIZE(kFontSizes); ++i)
        if (abs(kFontSizes[i] - pt) < best) { best = abs(kFontSizes[i] - pt); ssel = i; }
    SendMessageW(g_ed.cSize, CB_SETCURSEL, ssel, 0);
    SendMessageW(g_ed.tPadX, TBM_SETPOS, TRUE, g_edPadX);
    SendMessageW(g_ed.tPadY, TBM_SETPOS, TRUE, g_edPadY);
    EdSyncPadLabels();
    HWND sw[] = { g_ed.bOText, g_ed.bOBg, g_ed.bOLine };
    for (HWND b : sw) InvalidateRect(b, nullptr, TRUE);
}

// единая кнопка сброса: шрифт, размер, цвета, отступы, края и столбцы таблиц - к значениям по умолчанию
static void EdResetAll() {
    g_edFontName.clear();
    g_edFontPt = 0;
    g_edTextClr = g_edBgClr = g_edLineClr = kNoColor;
    g_edPadX = 8;
    g_edPadY = 4;
    for (int t = 0; t < 4; ++t) {
        g_edInsL[t] = 0;
        g_edInsR[t] = 0;
        for (int c = 0; c < 6; ++c) g_edColW[t][c] = 0;
    }
    EdApplyLook();
    for (int t = 0; t < 4; ++t) EdApplyColumns(t, true);
    EdSyncOptionControls();
    SettingsSave();
    EdSetStatus(TR(L"Настройки редактора шейдеров сброшены к значениям по умолчанию."));
}

static HWND EdList(HWND parent, int id, std::initializer_list<const wchar_t*> cols) {
    HWND h = Mk(parent, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, id);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);   // без белой сетки
    int i = 0;
    for (const wchar_t* c : cols) {
        LVCOLUMNW col = {};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = const_cast<LPWSTR>(c);
        col.cx = 200;
        ListView_InsertColumn(h, i++, &col);
    }
    HWND hdr = ListView_GetHeader(h);
    if (hdr) SetWindowSubclass(hdr, EdHeaderProc, 1, 0);
    return h;
}


// края таблиц можно двигать мышью (курсор ↔ рядом с левым или правым краем)
static int g_edDragT = -1, g_edDragSide = 0;

static bool EdHitEdge(POINT pt, int& t, int& side) {
    for (int i = 0; i < 4; ++i) {
        HWND h = EdTableHwnd(i);
        if (!h || kEdTableTab[i] != g_edTab) continue;
        RECT r;
        GetWindowRect(h, &r);
        MapWindowPoints(nullptr, g_edWnd.load(), (POINT*)&r, 2);
        if (pt.y < r.top || pt.y > r.bottom) continue;
        if (pt.x >= r.left - S(9) && pt.x < r.left) { t = i; side = 0; return true; }
        if (pt.x > r.right && pt.x <= r.right + S(9)) { t = i; side = 1; return true; }
    }
    return false;
}

// ---------- список пресетов: показывается одна папка, по папкам можно переходить ----------
static std::wstring g_edCurDir;                              // текущая папка списка (пусто = папка шейдеров)

static std::wstring EdTrimSlash(std::wstring s) {
    while (!s.empty() && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

static bool EdSamePath(const std::wstring& a, const std::wstring& b) {
    return lstrcmpiW(EdTrimSlash(a).c_str(), EdTrimSlash(b).c_str()) == 0;
}

static bool EdIsDirPath(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void EdSetPresetHeader(const std::wstring& text) {
    LVCOLUMNW col = {};
    col.mask = LVCF_TEXT;
    col.pszText = const_cast<LPWSTR>(text.c_str());
    ListView_SetColumn(g_ed.pList, 0, &col);
}

static void EdFillPresetList() {
    ListView_DeleteAllItems(g_ed.pList);
    g_edShown.clear();
    std::wstring f = LowerW(Trim(GetText(g_ed.find)));
    int row = 0;
    for (size_t i = 0; i < g_edAll.size(); ++i) {
        bool up = g_edAll[i].first == L"...";                // «назад» виден всегда
        if (!up && !f.empty() && LowerW(g_edAll[i].first).find(f) == std::wstring::npos) continue;
        LvAdd(g_ed.pList, row++, { g_edAll[i].first }, (LPARAM)i);
        g_edShown.push_back((int)i);
    }
}

// содержимое одной папки (без подпапок внутри): сначала папки, затем пресеты .slangp
static void EdScanDir(const std::wstring& dir, std::vector<std::pair<std::wstring, std::wstring>>& out,
                      int& nDirs, int& nFiles) {
    std::vector<std::pair<std::wstring, std::wstring>> dirs, files;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName;
            if (n == L"." || n == L"..") continue;
            std::wstring full = dir + L"\\" + n;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
                    dirs.push_back(std::make_pair(L"[" + n + L"]", full));
            } else if (FileExt(n) == L".slangp") {
                files.push_back(std::make_pair(n, full));
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    auto cmp = [](const std::pair<std::wstring, std::wstring>& a, const std::pair<std::wstring, std::wstring>& b) {
        return lstrcmpiW(a.first.c_str(), b.first.c_str()) < 0;
    };
    std::sort(dirs.begin(), dirs.end(), cmp);
    std::sort(files.begin(), files.end(), cmp);
    nDirs = (int)dirs.size();
    nFiles = (int)files.size();
    out.insert(out.end(), dirs.begin(), dirs.end());
    out.insert(out.end(), files.begin(), files.end());
}

static void EdScanAll() {
    g_edAll.clear();
    if (!g_shaderDir.empty() && EdIsDirPath(g_shaderDir)) {
        std::wstring root = EdTrimSlash(g_shaderDir);
        std::wstring cur = EdTrimSlash(g_edCurDir);
        bool inside = !cur.empty() && cur.size() >= root.size() &&
                      _wcsnicmp(cur.c_str(), root.c_str(), root.size()) == 0 &&
                      (cur.size() == root.size() || cur[root.size()] == L'\\') && EdIsDirPath(cur);
        if (!inside) cur = root;                              // выше папки шейдеров подняться нельзя
        g_edCurDir = cur;
        bool atRoot = EdSamePath(cur, root);
        if (!atRoot) {
            std::wstring up = FileDir(cur);
            if (up.size() < root.size()) up = root;
            g_edAll.push_back(std::make_pair(std::wstring(L"..."), up));
        }
        int nd = 0, nf = 0;
        EdScanDir(cur, g_edAll, nd, nf);
        std::wstring rel = cur.substr(root.size());
        for (auto& ch : rel) if (ch == L'\\') ch = L'/';
        std::wstring shown = FileName(root) + rel;
        EdSetPresetHeader(TR(L"Папка: ") + shown);
        EdSetStatus(TR(L"Папка: ") + shown + TR(L"  \u2014 папок: ") + std::to_wstring(nd) + TR(L", пресетов: ") +
                    std::to_wstring(nf) + L"  (" + cur + L")");
    } else {
        g_edCurDir.clear();
        EdSetPresetHeader(TR(L"Пресет"));
        EdSetStatus(TR(L"Папка шейдеров не задана: нажмите «Папка шейдеров…» и выберите shaders_slang из RetroArch."));
    }
    EdFillPresetList();
}

static void EdFillChainLists() {
    ListView_DeleteAllItems(g_ed.cList);
    for (size_t i = 0; i < g_edChain.size(); ++i)
        LvAdd(g_ed.cList, (int)i,
              { std::to_wstring(i + 1), FileName(g_edChain[i].path), std::to_wstring(g_edChain[i].seq),
                g_edChain[i].path }, (LPARAM)i);
    ListView_DeleteAllItems(g_ed.passList);
    for (size_t i = 0; i < g_edMerged.passes.size(); ++i) {
        const auto& ps = g_edMerged.passes[i];
        std::wstring info;
        for (const auto& kv : ps.kv) info += Utf8ToW(kv.first + "=" + kv.second) + L"   ";
        LvAdd(g_ed.passList, (int)i, { std::to_wstring(i), FileName(ps.path), info }, (LPARAM)i);
    }
}

static int EdSelParam() {
    int row = ListView_GetNextItem(g_ed.parList, -1, LVNI_SELECTED);
    if (row < 0) return -1;
    LVITEMW it = {};
    it.mask = LVIF_PARAM;
    it.iItem = row;
    ListView_GetItem(g_ed.parList, &it);
    return (int)it.lParam;
}

static void EdUpdateParamRow(int idx) {
    LVFINDINFOW fi = {};
    fi.flags = LVFI_PARAM;
    fi.lParam = idx;
    int row = ListView_FindItem(g_ed.parList, -1, &fi);
    if (row >= 0) {
        std::wstring t = FloatText(EdValue(g_edParams[idx]));
        ListView_SetItemText(g_ed.parList, row, 2, const_cast<LPWSTR>(t.c_str()));
    }
}

static void EdLoadParamPanel(int idx) {
    bool has = idx >= 0 && idx < (int)g_edParams.size();
    EnableWindow(g_ed.track, has);
    EnableWindow(g_ed.value, has);
    if (!has) { SetWindowTextW(g_ed.value, L""); return; }
    const SParam& p = g_edParams[idx];
    float v = EdValue(p);
    float span = p.maxv - p.minv;
    int pos = span > 0 ? (int)((v - p.minv) / span * 1000.0f + 0.5f) : 0;
    SendMessageW(g_ed.track, TBM_SETPOS, TRUE, IMax(0, IMin(pos, 1000)));
    SetWindowTextW(g_ed.value, FloatText(v).c_str());
}

static void EdFillParamList() {
    ListView_DeleteAllItems(g_ed.parList);
    std::wstring f = LowerW(Trim(GetText(g_ed.pf)));
    int row = 0;
    for (size_t i = 0; i < g_edParams.size(); ++i) {
        const SParam& p = g_edParams[i];
        std::wstring nm = Utf8ToW(p.name), ds = Utf8ToW(p.desc);
        if (!f.empty() && LowerW(nm).find(f) == std::wstring::npos && LowerW(ds).find(f) == std::wstring::npos)
            continue;
        LvAdd(g_ed.parList, row++, { nm, ds, FloatText(EdValue(p)), FloatText(p.init), FloatText(p.minv),
                                      FloatText(p.maxv) }, (LPARAM)i);
    }
    EdLoadParamPanel(-1);
}

static void EdRebuildAll() {
    EdRebuild();
    EdFillChainLists();
    EdFillParamList();
    SetTimer(g_edWnd.load(), kEdApplyTimer, 350, nullptr);          // применить к оверлею чуть позже
}

static void EdSetParam(int idx, float v) {
    if (idx < 0 || idx >= (int)g_edParams.size()) return;
    const SParam& p = g_edParams[idx];
    if (p.step > 0) v = p.minv + floorf((v - p.minv) / p.step + 0.5f) * p.step;
    v = fminf(fmaxf(v, p.minv), p.maxv);
    g_edUser[p.name] = v;
    EdUpdateParamRow(idx);
    EdLoadParamPanel(idx);
    SetTimer(g_edWnd.load(), kEdApplyTimer, 350, nullptr);
}

static void EdShowTab(int t) {
    g_edTab = t;
    // все четыре вкладки: раньше цикл доходил только до третьей, и «Вид» был виден всегда поверх остальных
    for (int i = 0; i < 4; ++i)
        for (HWND h : g_ed.group[i]) ShowWindow(h, i == t ? SW_SHOW : SW_HIDE);
    for (int i = 0; i < 4; ++i) InvalidateRect(g_ed.tab[i], nullptr, TRUE);
    HWND w = g_edWnd.load();
    if (w) InvalidateRect(w, nullptr, TRUE);
    Log(L"Редактор: открыта вкладка %d", t);
}

// ---------- действия ----------
static int EdSelectedIndex() {
    int row = ListView_GetNextItem(g_ed.pList, -1, LVNI_SELECTED);
    if (row < 0) return -1;
    LVITEMW it = {};
    it.mask = LVIF_PARAM;
    it.iItem = row;
    ListView_GetItem(g_ed.pList, &it);
    return (it.lParam >= 0 && it.lParam < (LPARAM)g_edAll.size()) ? (int)it.lParam : -1;
}

static bool EdSelectedIsDir() {
    int i = EdSelectedIndex();
    return i >= 0 && EdIsDirPath(g_edAll[(size_t)i].second);
}

// путь выбранного пресета; для папки и пустого выбора - пусто
static std::wstring EdSelectedPresetPath() {
    int i = EdSelectedIndex();
    if (i < 0 || EdIsDirPath(g_edAll[(size_t)i].second)) return L"";
    return g_edAll[(size_t)i].second;
}

// выбрана папка («...» или обычная): перейти в неё; true - переход выполнен
static bool EdEnterSelectedFolder() {
    int i = EdSelectedIndex();
    if (i < 0 || !EdIsDirPath(g_edAll[(size_t)i].second)) return false;
    std::wstring target = g_edAll[(size_t)i].second;
    bool goUp = g_edAll[(size_t)i].first == L"...";
    std::wstring from = g_edCurDir;                          // при возврате выделим папку, из которой вышли
    g_edCurDir = target;
    SetWindowTextW(g_ed.find, L"");                          // поиск относится к одной папке
    EdScanAll();
    int sel = 0;
    if (goUp) {
        for (size_t r = 0; r < g_edShown.size(); ++r)
            if (EdSamePath(g_edAll[(size_t)g_edShown[r]].second, from)) { sel = (int)r; break; }
    }
    if (ListView_GetItemCount(g_ed.pList) > 0) {
        ListView_SetItemState(g_ed.pList, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g_ed.pList, sel, FALSE);
    }
    return true;
}

static void EdAddPreset(const std::wstring& path, bool prepend) {
    EdEntry e;
    e.path = path;
    e.seq = ++g_edSeq;
    if (prepend) g_edChain.insert(g_edChain.begin(), e);
    else g_edChain.push_back(e);
    g_edTargetFile.clear();
    EdRebuildAll();
    EdShowTab(1);
    EdSetStatus(TR(L"Добавлено в ") + std::wstring(prepend ? TR(L"начало") : TR(L"конец")) + TR(L" цепочки: ") + FileName(path));
}

static void EdEditPreset(const std::wstring& path) {
    g_edChain.clear();
    g_edUser.clear();
    g_edSeq = 1;
    EdEntry e;
    e.path = path;
    e.seq = 1;
    g_edChain.push_back(e);
    g_edTargetFile = path;
    EdRebuildAll();
    EdShowTab(2);
    EdSetStatus(TR(L"Открыт для редактирования: ") + path);
}

static void EdSave(bool asNew) {
    if (g_edMerged.passes.empty()) { EdSetStatus(TR(L"В цепочке нет шейдеров: нечего сохранять.")); return; }
    std::wstring target = g_edTargetFile;
    if (asNew || target.empty() || g_edChain.size() != 1) {
        wchar_t file[MAX_PATH * 2] = {};
        if (!target.empty()) wcsncpy_s(file, FileName(target).c_str(), _TRUNCATE);
        std::wstring startDir = !target.empty() ? FileDir(target) : g_shaderDir;
        OPENFILENAMEW ofn = {};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = g_edWnd.load();
        ofn.lpstrFilter = MakeFilter(5, L"Пресеты шейдеров (*.slangp)", L"*.slangp", false);
        ofn.lpstrFile = file;
        ofn.nMaxFile = ARRAYSIZE(file);
        ofn.lpstrDefExt = L"slangp";
        ofn.lpstrTitle = TR(L"Сохранить пресет шейдера");
        ofn.lpstrInitialDir = startDir.empty() ? nullptr : startDir.c_str();
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&ofn)) return;
        target = file;
        if (FileExt(target) != L".slangp") target += L".slangp";          // расширение всегда .slangp
    }
    if (!EdWritePresetFile(target, true)) { EdSetStatus(TR(L"Не удалось сохранить: ") + target); return; }
    g_edTargetFile = target;
    EdScanAll();                                                           // новый файл появится в списке пресетов
    ApplyPresetToOverlay(target);                                          // выбранный пресет включится в игре при закрытии
    Log(L"Редактор: сохранён пресет %ls", target.c_str());
    EdSetStatus(TR(L"Сохранено: ") + target + ((g_edTarget && IsWindow(g_edTarget)) ? TR(L" (в игре включится при закрытии редактора)") : L""));
}

// ---------- окно ----------

static void EdLayout() {
    HWND h = g_edWnd.load();
    if (!h || !g_ed.pList) return;
    RECT rc;
    GetClientRect(h, &rc);
    int W = rc.right, H = rc.bottom;
    const int M = S(12), G = S(8);
    int rowH = IMax(S(30), g_edFontH + S(12));
    int btnH = rowH + S(6);
    int tbH = IMax(S(42), g_edFontH + S(18));
    int aw = W - 2 * M;
    // положение таблиц: левый и правый края можно сдвигать мышью
    auto tx = [&](int t) { return M + S(g_edInsL[t]); };
    auto tw = [&](int t) { return IMax(aw - S(g_edInsL[t]) - S(g_edInsR[t]), S(160)); };

    int x = M;
    for (int i = 0; i < 4; ++i) { MoveWindow(g_ed.tab[i], x, M, EFS(150), tbH, TRUE); x += EFS(150) + G; }
    int rx = W - M;
    HWND acts[] = { g_ed.bClose, g_ed.bApply, g_ed.bSaveAs, g_ed.bSave };
    int widths[] = { EFS(120), EFS(130), EFS(170), EFS(130) };
    for (int i = 0; i < 4; ++i) { rx -= widths[i]; MoveWindow(acts[i], rx, M, widths[i], tbH, TRUE); rx -= G; }

    int keyW = EFS(380);
    MoveWindow(g_ed.bKey, W - M - keyW, H - M - rowH, keyW, rowH, TRUE);
    MoveWindow(g_ed.status, M, H - M - rowH + S(4), W - 3 * M - keyW, rowH, TRUE);

    int ay = M + tbH + G * 2;
    int areaBottom = H - M - rowH - G;

    // вкладка «Пресеты»
    MoveWindow(g_ed.lblFind, M, ay + S(5), EFS(80), rowH, TRUE);
    MoveWindow(g_ed.find, M + EFS(90), ay, EFS(360), rowH, TRUE);
    MoveWindow(g_ed.bFolder, M + EFS(90) + EFS(360) + G, ay, EFS(220), rowH, TRUE);
    MoveWindow(g_ed.bBrowse, M + EFS(90) + EFS(360) + G + EFS(220) + G, ay, EFS(150), rowH, TRUE);
    int pBtnY = areaBottom - btnH;
    int pListY = ay + rowH + G;
    MoveWindow(g_ed.pList, tx(0), pListY, tw(0), IMax(pBtnY - G - pListY, 50), TRUE);
    HWND pb[] = { g_ed.bPApply, g_ed.bPEdit, g_ed.bPPre, g_ed.bPApp };
    int px = M;
    for (HWND b : pb) { MoveWindow(b, px, pBtnY, EFS(260), btnH, TRUE); px += EFS(260) + G; }

    // вкладка «Цепочка»
    int h1 = (areaBottom - ay) * 38 / 100;
    MoveWindow(g_ed.cList, tx(1), ay, tw(1), h1, TRUE);
    int cbY = ay + h1 + G;
    HWND cb[] = { g_ed.bCDel, g_ed.bCUp, g_ed.bCDown, g_ed.bCClr };
    int cx = M;
    for (HWND b : cb) { MoveWindow(b, cx, cbY, EFS(190), btnH, TRUE); cx += EFS(190) + G; }
    int lblY = cbY + btnH + G;
    MoveWindow(g_ed.lblPass, M, lblY, aw, rowH, TRUE);
    int passY = lblY + rowH;
    MoveWindow(g_ed.passList, tx(2), passY, tw(2), IMax(areaBottom - passY, 50), TRUE);

    // вкладка «Параметры»
    MoveWindow(g_ed.lblPF, M, ay + S(5), EFS(80), rowH, TRUE);
    MoveWindow(g_ed.pf, M + EFS(90), ay, EFS(360), rowH, TRUE);
    int panelH = btnH * 2 + G * 3;
    int parY = ay + rowH + G;
    MoveWindow(g_ed.parList, tx(3), parY, tw(3), IMax(areaBottom - panelH - G - parY, 50), TRUE);
    int rA = areaBottom - panelH + G;
    int valW = EFS(150), pmW = EFS(54);
    int trackW = IMax(aw - valW - 2 * pmW - 3 * G, 100);
    MoveWindow(g_ed.track, M, rA, trackW, btnH, TRUE);
    MoveWindow(g_ed.value, M + trackW + G, rA, valW, rowH, TRUE);
    MoveWindow(g_ed.bMinus, M + trackW + G + valW + G, rA, pmW, btnH, TRUE);
    MoveWindow(g_ed.bPlus, M + trackW + G + valW + G + pmW + G, rA, pmW, btnH, TRUE);
    int rB = rA + btnH + G;
    MoveWindow(g_ed.bPReset, M, rB, EFS(250), btnH, TRUE);
    MoveWindow(g_ed.bPResetAll, M + EFS(250) + G, rB, EFS(250), btnH, TRUE);
    MoveWindow(g_ed.hint, M + 2 * (EFS(250) + G), rB + S(4), IMax(aw - 2 * (EFS(250) + G), 100), rowH, TRUE);

    // вкладка «Вид»
    int oy = ay;
    int lw = EFS(170);
    MoveWindow(g_ed.lblFont, M, oy + S(5), lw, rowH, TRUE);
    MoveWindow(g_ed.cFont, M + lw, oy, EFS(420), EFS(320), TRUE);
    MoveWindow(g_ed.lblSize, M + lw + EFS(420) + G * 2, oy + S(5), EFS(110), rowH, TRUE);
    MoveWindow(g_ed.cSize, M + lw + EFS(420) + G * 2 + EFS(110), oy, EFS(110), EFS(320), TRUE);
    oy += rowH + G * 2;
    int bw3 = EFS(300);
    MoveWindow(g_ed.bOText, M, oy, bw3, btnH, TRUE);
    MoveWindow(g_ed.bOBg, M + bw3 + G, oy, bw3, btnH, TRUE);
    MoveWindow(g_ed.bOLine, M + 2 * (bw3 + G), oy, bw3, btnH, TRUE);
    oy += btnH + G * 2;
    int lw2 = EFS(520);
    MoveWindow(g_ed.lblPadX, M, oy + S(4), lw2, rowH, TRUE);
    MoveWindow(g_ed.tPadX, M + lw2, oy, EFS(360), btnH, TRUE);
    MoveWindow(g_ed.vPadX, M + lw2 + EFS(360) + G, oy + S(4), EFS(100), rowH, TRUE);
    oy += btnH + G;
    MoveWindow(g_ed.lblPadY, M, oy + S(4), lw2, rowH, TRUE);
    MoveWindow(g_ed.tPadY, M + lw2, oy, EFS(360), btnH, TRUE);
    MoveWindow(g_ed.vPadY, M + lw2 + EFS(360) + G, oy + S(4), EFS(100), rowH, TRUE);
    oy += btnH + G * 2;
    MoveWindow(g_ed.bOReset, M, oy, EFS(520), btnH, TRUE);
    oy += btnH + G * 2;
    MoveWindow(g_ed.oHint, M, oy, aw, rowH * 5, TRUE);
}

static HWND EdBtn(HWND parent, const wchar_t* text, int id) {
    return Mk(parent, L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, id);
}

static void EdCreateControls(HWND h) {
    g_ed = EdUi();
    g_ed.tab[0] = EdBtn(h, TR(L"Пресеты"), ID_E_TAB1);
    g_ed.tab[1] = EdBtn(h, TR(L"Цепочка"), ID_E_TAB2);
    g_ed.tab[2] = EdBtn(h, TR(L"Параметры"), ID_E_TAB3);
    g_ed.tab[3] = EdBtn(h, TR(L"Вид"), ID_E_TAB4);
    g_ed.bSave = EdBtn(h, TR(L"Сохранить"), ID_E_SAVE);
    g_ed.bSaveAs = EdBtn(h, TR(L"Сохранить как…"), ID_E_SAVEAS);
    g_ed.bApply = EdBtn(h, TR(L"Применить"), ID_E_APPLY);
    g_ed.bClose = EdBtn(h, TR(L"Закрыть (Esc)"), ID_E_CLOSE);
    g_ed.bKey = EdBtn(h, KeyBtnText(g_edKey, g_edMods).c_str(), ID_E_KEY);
    g_ed.status = Mk(h, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, ID_E_STATUS);

    // пресеты
    g_ed.lblFind = Mk(h, L"STATIC", TR(L"Поиск:"), SS_LEFT, ID_E_LBL);
    g_ed.find = Mk(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, ID_E_FIND);
    g_ed.bFolder = EdBtn(h, TR(L"Папка шейдеров…"), ID_E_FOLDER);
    g_ed.bBrowse = EdBtn(h, TR(L"Обзор…"), ID_E_BROWSE);
    g_ed.pList = EdList(h, ID_E_PLIST, { TR(L"Пресет (путь относительно папки шейдеров)") });
    g_ed.bPApply = EdBtn(h, TR(L"Применить к игре"), ID_E_P_APPLY);
    g_ed.bPEdit = EdBtn(h, TR(L"Редактировать (заменить цепочку)"), ID_E_P_EDIT);
    g_ed.bPPre = EdBtn(h, TR(L"Добавить в начало цепочки"), ID_E_P_PRE);
    g_ed.bPApp = EdBtn(h, TR(L"Добавить в конец цепочки"), ID_E_P_APP);
    g_ed.group[0] = { g_ed.lblFind, g_ed.find, g_ed.bFolder, g_ed.bBrowse, g_ed.pList, g_ed.bPApply, g_ed.bPEdit,
                      g_ed.bPPre, g_ed.bPApp };

    // цепочка
    g_ed.cList = EdList(h, ID_E_CLIST, { TR(L"№"), TR(L"Пресет"), TR(L"Выбран №"), TR(L"Путь") });
    g_ed.bCDel = EdBtn(h, TR(L"Убрать из цепочки"), ID_E_C_DEL);
    g_ed.bCUp = EdBtn(h, TR(L"Выше"), ID_E_C_UP);
    g_ed.bCDown = EdBtn(h, TR(L"Ниже"), ID_E_C_DOWN);
    g_ed.bCClr = EdBtn(h, TR(L"Очистить цепочку"), ID_E_C_CLR);
    g_ed.lblPass = Mk(h, L"STATIC", TR(L"Проходы шейдеров (в порядке выполнения):"), SS_LEFT, ID_E_LBL);
    g_ed.passList = EdList(h, ID_E_PASSLIST, { TR(L"№"), TR(L"Шейдер"), TR(L"Настройки прохода") });
    g_ed.group[1] = { g_ed.cList, g_ed.bCDel, g_ed.bCUp, g_ed.bCDown, g_ed.bCClr, g_ed.lblPass, g_ed.passList };

    // параметры
    g_ed.lblPF = Mk(h, L"STATIC", TR(L"Поиск:"), SS_LEFT, ID_E_LBL);
    g_ed.pf = Mk(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, ID_E_PFIND);
    g_ed.parList = EdList(h, ID_E_PARLIST, { TR(L"Параметр"), TR(L"Описание"), TR(L"Значение"), TR(L"По умолчанию"), TR(L"Мин"), TR(L"Макс") });
    g_ed.track = Mk(h, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, ID_E_TRACK);
    SendMessageW(g_ed.track, TBM_SETRANGE, TRUE, MAKELONG(0, 1000));
    g_ed.value = Mk(h, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, ID_E_VALUE);
    g_ed.bMinus = EdBtn(h, L"\u2212", ID_E_PM);
    g_ed.bPlus = EdBtn(h, L"+", ID_E_PP);
    g_ed.bPReset = EdBtn(h, TR(L"Сбросить параметр"), ID_E_PRESET1);
    g_ed.bPResetAll = EdBtn(h, TR(L"Сбросить все параметры"), ID_E_PRESETALL);
    g_ed.hint = Mk(h, L"STATIC", TR(L"Стрелки ← → на выбранной строке меняют значение на один шаг. Enter в поле значения - применить."),
                   SS_LEFT | SS_NOPREFIX, ID_HINT);
    g_ed.group[2] = { g_ed.lblPF, g_ed.pf, g_ed.parList, g_ed.track, g_ed.value, g_ed.bMinus, g_ed.bPlus,
                      g_ed.bPReset, g_ed.bPResetAll, g_ed.hint };

    // вид окон редактора (действует только здесь, остальные окна лаунчера не меняются)
    g_ed.lblFont = Mk(h, L"STATIC", TR(L"Шрифт текста:"), SS_LEFT, ID_E_LBL);
    g_ed.cFont = Mk(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_E_O_FONT);
    g_ed.lblSize = Mk(h, L"STATIC", TR(L"Размер:"), SS_LEFT, ID_E_LBL);
    g_ed.cSize = Mk(h, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, ID_E_O_SIZE);
    {
        std::vector<std::wstring> fonts = ListFonts();
        for (const auto& f : fonts) SendMessageW(g_ed.cFont, CB_ADDSTRING, 0, (LPARAM)f.c_str());
        for (int i = 0; i < (int)ARRAYSIZE(kFontSizes); ++i) {
            wchar_t b[8];
            swprintf_s(b, L"%d", kFontSizes[i]);
            SendMessageW(g_ed.cSize, CB_ADDSTRING, 0, (LPARAM)b);
        }
    }
    g_ed.bOText = EdBtn(h, TR(L"Цвет текста…"), ID_E_O_TEXT);
    g_ed.bOBg = EdBtn(h, TR(L"Цвет фона таблиц…"), ID_E_O_BG);
    g_ed.bOLine = EdBtn(h, TR(L"Цвет границ и линий…"), ID_E_O_LINE);
    g_ed.lblPadX = Mk(h, L"STATIC", TR(L"Отступ текста от краёв ячейки по горизонтали:"), SS_LEFT, ID_E_LBL);
    g_ed.tPadX = Mk(h, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, ID_E_O_PADX);
    SendMessageW(g_ed.tPadX, TBM_SETRANGE, TRUE, MAKELONG(0, 40));
    g_ed.vPadX = Mk(h, L"STATIC", L"", SS_LEFT, ID_E_LBL);
    g_ed.lblPadY = Mk(h, L"STATIC", TR(L"Отступ текста сверху и снизу (высота строк):"), SS_LEFT, ID_E_LBL);
    g_ed.tPadY = Mk(h, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, ID_E_O_PADY);
    SendMessageW(g_ed.tPadY, TBM_SETRANGE, TRUE, MAKELONG(0, 30));
    g_ed.vPadY = Mk(h, L"STATIC", L"", SS_LEFT, ID_E_LBL);
    g_ed.bOReset = EdBtn(h, TR(L"Сбросить ВСЕ настройки редактора шейдеров"), ID_E_O_RESET);
    g_ed.oHint = Mk(h, L"STATIC",
                    TR(L"Эти настройки действуют только в редакторе шейдеров, остальные окна лаунчера не меняются.\n"
                    L"Края таблиц можно двигать мышью: подведите курсор к левому или правому краю таблицы (он станет "
                    L"двусторонней стрелкой) и потяните. Ширину столбцов меняйте перетаскиванием границ в заголовке "
                    L"таблицы. Всё сохраняется автоматически при закрытии редактора."),
                    SS_LEFT | SS_NOPREFIX, ID_HINT);
    g_ed.group[3] = { g_ed.lblFont, g_ed.cFont, g_ed.lblSize, g_ed.cSize, g_ed.bOText, g_ed.bOBg, g_ed.bOLine,
                      g_ed.lblPadX, g_ed.tPadX, g_ed.vPadX, g_ed.lblPadY, g_ed.tPadY, g_ed.vPadY, g_ed.bOReset,
                      g_ed.oHint };

    EnableWindow(g_ed.track, FALSE);
    EnableWindow(g_ed.value, FALSE);
    HWND lists[] = { g_ed.pList, g_ed.cList, g_ed.passList, g_ed.parList };
    for (HWND l : lists) SetWindowTheme(l, g_themeMode == 0 ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    HWND edits[] = { g_ed.find, g_ed.pf, g_ed.value, g_ed.cFont, g_ed.cSize };
    for (HWND e : edits) ThemeCtl(e, L"DarkMode_CFD", nullptr);
}

static const UINT_PTR kEdTopTimer = 2;

// после закрытия редактора: развернуть игру, вернуть оверлей (прежний или выбранный в редакторе)
static void EdRestoreAfterClose() {
    HWND t = g_edTarget;
    bool haveGame = t && IsWindow(t);
    Log(L"Редактор шейдеров: закрытие (игра: %ls, свёрнута редактором: %ls, пресет из редактора: %ls)",
        haveGame ? L"да" : L"нет", g_edGameMinimized ? L"да" : L"нет", g_edPending.empty() ? L"нет" : g_edPending.c_str());

    if (haveGame && g_edGameMinimized) {
        ShowWindowAsync(t, SW_RESTORE);
        ForceForeground(t);
        g_edReturnWnd = t;                                      // повторно вернём фокус чуть позже: игра разворачивается не мгновенно
        if (g_hwnd) SetTimer(g_hwnd, kTimerEdReturn, 500, nullptr);
    }
    if (g_edLauncherWasMin && g_hwnd) ShowWindow(g_hwnd, SW_SHOWMINNOACTIVE);

    std::wstring preset;
    int src = 0;
    if (haveGame) {
        if (!g_edPending.empty()) {
            Game* g = FindGame(g_capGameId);
            preset = g_edPending;
            src = (g && g->ownSrc) ? g->srcMode : g_shaderSrc;
        } else if (g_edResume && !g_edResumePreset.empty()) {
            preset = g_edResumePreset;
            src = g_edResumeSrc;
        }
    }
    if (!preset.empty() && !g_quitting) StartOverlay(t, preset, src);

    g_edPending.clear();
    g_edResumePreset.clear();
    g_edResume = false;
    g_edGameMinimized = false;
    g_edLauncherWasMin = false;
    g_edTarget = nullptr;
}

static LRESULT CALLBACK EditorProc(HWND hwnd, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        g_edWnd = hwnd;
        EdRebuildBrush();
        EdCreateControls(hwnd);
        EdApplyLook();
        EdSyncOptionControls();
        SetTimer(hwnd, kEdTopTimer, 700, nullptr);              // сторож: если игра развернулась сама, свернуть её снова
        return 0;

    case WM_SIZE:
        EdLayout();
        return 0;

    // окно неподвижно: любое перемещение или изменение размера возвращается к рабочей области монитора
    case WM_WINDOWPOSCHANGING: {
        WINDOWPOS* wp = (WINDOWPOS*)l;
        if (!(wp->flags & SWP_NOMOVE) || !(wp->flags & SWP_NOSIZE)) {
            wp->x = g_edRect.left;
            wp->y = g_edRect.top;
            wp->cx = g_edRect.right - g_edRect.left;
            wp->cy = g_edRect.bottom - g_edRect.top;
            wp->flags &= ~(SWP_NOMOVE | SWP_NOSIZE);
        }
        break;
    }

    case WM_SYSCOMMAND: {
        UINT c = (UINT)(w & 0xFFF0);
        if (c == SC_MOVE || c == SC_SIZE || c == SC_MAXIMIZE || c == SC_MINIMIZE) return 0;
        break;
    }

    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE:                                      // сменилась панель задач или разрешение: подогнать под рабочую область
        if (m == WM_DISPLAYCHANGE || w == SPI_SETWORKAREA) {
            MONITORINFO mi = {};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                g_edRect = mi.rcWork;
                SetWindowPos(hwnd, nullptr, g_edRect.left, g_edRect.top, g_edRect.right - g_edRect.left,
                             g_edRect.bottom - g_edRect.top, SWP_NOZORDER | SWP_NOACTIVATE);
                Log(L"Редактор: рабочая область изменилась: %d,%d-%d,%d", (int)g_edRect.left, (int)g_edRect.top,
                    (int)g_edRect.right, (int)g_edRect.bottom);
            }
        }
        break;

    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)w, &rc, g_brBg);
        return 1;
    }

    case WM_ACTIVATE:                                      // подсветка фокуса только у активного окна
        InvalidateRect(hwnd, nullptr, FALSE);
        break;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        HWND frames[] = { g_ed.pList, g_ed.cList, g_ed.passList, g_ed.parList, g_ed.find, g_ed.pf, g_ed.value,
                          g_ed.cFont, g_ed.cSize };
        for (HWND c : frames)
            if (c && IsWindowVisible(c)) EdFrame(hwnd, c, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return EdCtlColor(m, (HDC)w, (HWND)l);

    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)l;
        if (d->CtlType != ODT_BUTTON) break;
        COLORREF face = kNoColor;
        int id = (int)d->CtlID;
        if (id >= ID_E_TAB1 && id <= ID_E_TAB4 && g_edTab == id - ID_E_TAB1) face = g_th.sel;
        else if (id == ID_E_O_TEXT) face = EdTextColor();
        else if (id == ID_E_O_BG) face = EdBgColor();
        else if (id == ID_E_O_LINE) face = EdLineColor();
        EdDrawButton(d, face, id == ID_E_KEY);
        return TRUE;
    }

    case WM_SETCURSOR: {
        if ((HWND)w == hwnd && LOWORD(l) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
            int t, side;
            if (g_edDragT >= 0 || EdHitEdge(p, t, side)) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        int t, side;
        if (EdHitEdge(p, t, side)) {
            g_edDragT = t;
            g_edDragSide = side;
            SetCapture(hwnd);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_edDragT >= 0) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            int Wd = rc.right, M = S(12), aw = Wd - 2 * M, x = GET_X_LPARAM(l);
            int t = g_edDragT;
            if (g_edDragSide == 0) {
                int v = IMax(0, IMin(x - M, aw - S(g_edInsR[t]) - S(160)));
                g_edInsL[t] = MulDiv(v, 96, g_dpi);
            } else {
                int v = IMax(0, IMin((Wd - M) - x, aw - S(g_edInsL[t]) - S(160)));
                g_edInsR[t] = MulDiv(v, 96, g_dpi);
            }
            EdLayout();
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_edDragT >= 0) {
            g_edDragT = -1;
            ReleaseCapture();
            SettingsSave();
        }
        return 0;

    case WM_HSCROLL: {
        HWND src = (HWND)l;
        if (src == g_ed.track) {
            int idx = EdSelParam();
            if (idx >= 0) {
                const SParam& p = g_edParams[idx];
                int pos = (int)SendMessageW(g_ed.track, TBM_GETPOS, 0, 0);
                float v = p.minv + (p.maxv - p.minv) * (float)pos / 1000.0f;
                if (p.step > 0) v = p.minv + floorf((v - p.minv) / p.step + 0.5f) * p.step;
                v = fminf(fmaxf(v, p.minv), p.maxv);
                g_edUser[p.name] = v;
                EdUpdateParamRow(idx);
                SetWindowTextW(g_ed.value, FloatText(v).c_str());
                SetTimer(hwnd, kEdApplyTimer, 350, nullptr);
            }
        } else if (src == g_ed.tPadX || src == g_ed.tPadY) {
            int v = (int)SendMessageW(src, TBM_GETPOS, 0, 0);
            if (src == g_ed.tPadX) g_edPadX = v; else g_edPadY = v;
            EdSyncPadLabels();
            for (int t = 0; t < 4; ++t) {
                HWND lv = EdTableHwnd(t);
                if (!lv) continue;
                if (src == g_ed.tPadY) EdApplyRowHeight(lv);
                InvalidateRect(lv, nullptr, TRUE);
                HWND hd = ListView_GetHeader(lv);
                if (hd) InvalidateRect(hd, nullptr, TRUE);
            }
            if (LOWORD(w) == TB_ENDTRACK) SettingsSave();
        }
        return 0;
    }

    case WM_TIMER:
        if (w == kEdApplyTimer) {
            KillTimer(hwnd, kEdApplyTimer);
            EdApplyLive();
        } else if (w == kEdTopTimer) {
            // Окно больше не «всегда сверху»: постоянное поднятие закрывало выпадающие списки шрифта и размера.
            // Сторож срабатывает только если игра сама развернулась и стала активной.
            HWND gw = g_edTarget;
            if (g_edGameMinimized && gw && IsWindow(gw) && !IsIconic(gw) && GetForegroundWindow() == gw) {
                Log(L"Редактор: игра развернулась сама, сворачиваю снова");
                ShowWindowAsync(gw, SW_MINIMIZE);
                ForceForeground(hwnd);
            }
        }
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(w), code = HIWORD(w);
        if (code == CBN_SETFOCUS || code == CBN_KILLFOCUS || code == EN_SETFOCUS || code == EN_KILLFOCUS ||
            code == LBN_SETFOCUS || code == LBN_KILLFOCUS)
            InvalidateRect(hwnd, nullptr, FALSE);          // рамка элемента с фокусом
        switch (id) {
        case ID_E_TAB1: case ID_E_TAB2: case ID_E_TAB3: case ID_E_TAB4: EdShowTab(id - ID_E_TAB1); break;
        case ID_E_SAVE: EdSave(false); break;
        case ID_E_SAVEAS: EdSave(true); break;
        case ID_E_APPLY:
            KillTimer(hwnd, kEdApplyTimer);
            EdApplyLive();
            EdSetStatus(TR(L"Применено: ") + EdApplyNote() + L".");
            break;
        case ID_E_CLOSE: PostMessageW(hwnd, WM_CLOSE, 0, 0); break;
        case ID_E_KEY:
            g_edWaitKey = true;
            SetWindowTextW(g_ed.bKey, TR(L"Нажмите клавишу вызова редактора…  (Esc \u2014 отмена)"));
            SetFocus(hwnd);
            break;
        case ID_E_FIND:
            if (code == EN_CHANGE) EdFillPresetList();
            break;
        case ID_E_PFIND:
            if (code == EN_CHANGE) EdFillParamList();
            break;
        case ID_E_FOLDER: {
            std::wstring dir;
            if (PickFolder(hwnd, TR(L"Папка с шейдерами RetroArch (shaders_slang)"), dir)) {
                g_shaderDir = dir;
                g_edCurDir.clear();                          // новый корень: список начинается с него
                SettingsSave();
                EdScanAll();
            }
            break;
        }
        case ID_E_BROWSE: {
            std::wstring out;
            if (BrowseFile(hwnd, kFilterShaders, TR(L"Выберите пресет шейдера (.slangp)"), g_shaderDir, out)) {
                g_edAll.insert(g_edAll.begin(), std::make_pair(TR(L"[выбран вручную] ") + FileName(out), out));
                SetWindowTextW(g_ed.find, L"");
                EdFillPresetList();
                ListView_SetItemState(g_ed.pList, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            }
            break;
        }
        case ID_E_P_APPLY: {
            if (EdEnterSelectedFolder()) break;              // на папке «Выбрать» (A на геймпаде) открывает её
            std::wstring p = EdSelectedPresetPath();
            if (p.empty()) { EdSetStatus(TR(L"Сначала выберите пресет в списке.")); break; }
            ApplyPresetToOverlay(p);
            EdSetStatus(TR(L"Пресет выбран: ") + p + L" (" + EdApplyNote() + L")");
            break;
        }
        case ID_E_P_EDIT: {
            std::wstring p = EdSelectedPresetPath();
            if (p.empty()) EdSetStatus(TR(L"Сначала выберите пресет в списке."));
            else EdEditPreset(p);
            break;
        }
        case ID_E_P_PRE:
        case ID_E_P_APP: {
            std::wstring p = EdSelectedPresetPath();
            if (p.empty()) EdSetStatus(TR(L"Сначала выберите пресет в списке."));
            else EdAddPreset(p, id == ID_E_P_PRE);
            break;
        }
        case ID_E_C_DEL:
        case ID_E_C_UP:
        case ID_E_C_DOWN: {
            int row = ListView_GetNextItem(g_ed.cList, -1, LVNI_SELECTED);
            if (row < 0 || row >= (int)g_edChain.size()) break;
            if (id == ID_E_C_DEL) g_edChain.erase(g_edChain.begin() + row);
            else if (id == ID_E_C_UP && row > 0) std::swap(g_edChain[row], g_edChain[row - 1]);
            else if (id == ID_E_C_DOWN && row + 1 < (int)g_edChain.size()) std::swap(g_edChain[row], g_edChain[row + 1]);
            g_edTargetFile.clear();
            EdRebuildAll();
            break;
        }
        case ID_E_C_CLR:
            g_edChain.clear();
            g_edUser.clear();
            g_edTargetFile.clear();
            EdRebuildAll();
            EdSetStatus(TR(L"Цепочка очищена."));
            break;
        case ID_E_PM:
        case ID_E_PP: {
            int idx = EdSelParam();
            if (idx >= 0) EdSetParam(idx, EdValue(g_edParams[idx]) + (id == ID_E_PP ? 1 : -1) * g_edParams[idx].step);
            break;
        }
        case ID_E_PRESET1: {
            int idx = EdSelParam();
            if (idx >= 0) EdSetParam(idx, g_edParams[idx].init);
            break;
        }
        case ID_E_PRESETALL:
            g_edUser.clear();
            EdFillParamList();
            SetTimer(hwnd, kEdApplyTimer, 350, nullptr);
            break;

        // ----- вкладка «Вид» -----
        case ID_E_O_FONT:
            if (code == CBN_SELCHANGE) {
                int i = (int)SendMessageW(g_ed.cFont, CB_GETCURSEL, 0, 0);
                if (i >= 0) {
                    wchar_t b[128] = {};
                    SendMessageW(g_ed.cFont, CB_GETLBTEXT, i, (LPARAM)b);
                    g_edFontName = b;
                    Log(L"Редактор: шрифт %ls", b);
                    EdApplyLook();
                    SettingsSave();
                }
            }
            break;
        case ID_E_O_SIZE:
            if (code == CBN_SELCHANGE) {
                int i = (int)SendMessageW(g_ed.cSize, CB_GETCURSEL, 0, 0);
                if (i >= 0 && i < (int)ARRAYSIZE(kFontSizes)) {
                    g_edFontPt = kFontSizes[i];
                    Log(L"Редактор: размер шрифта %d", g_edFontPt);
                    EdApplyLook();
                    SettingsSave();
                }
            }
            break;
        case ID_E_O_TEXT:
        case ID_E_O_BG:
        case ID_E_O_LINE: {
            COLORREF c = id == ID_E_O_TEXT ? EdTextColor() : (id == ID_E_O_BG ? EdBgColor() : EdLineColor());
            if (PickColor(hwnd, c)) {
                if (id == ID_E_O_TEXT) g_edTextClr = c;
                else if (id == ID_E_O_BG) g_edBgClr = c;
                else g_edLineClr = c;
                EdApplyLook();
                EdSyncOptionControls();
                SettingsSave();
            }
            break;
        }
        case ID_E_O_RESET:
            EdResetAll();
            break;
        }
        return 0;
    }

    case WM_NOTIFY: {
        NMHDR* nh = (NMHDR*)l;
        if (nh->code == NM_SETFOCUS || nh->code == NM_KILLFOCUS) InvalidateRect(hwnd, nullptr, FALSE);
        if (nh->code == NM_CUSTOMDRAW &&
            (nh->idFrom == ID_E_PLIST || nh->idFrom == ID_E_CLIST || nh->idFrom == ID_E_PASSLIST ||
             nh->idFrom == ID_E_PARLIST))
            return EdListCustomDraw((NMLVCUSTOMDRAW*)l);
        if (nh->idFrom == ID_E_PLIST && (nh->code == NM_DBLCLK || nh->code == LVN_ITEMACTIVATE)) {
            if (EdSelectedIsDir()) {                            // двойной щелчок / Enter на папке - перейти в неё
                if (nh->code == LVN_ITEMACTIVATE) EdEnterSelectedFolder();
                return 0;
            }
            std::wstring p = EdSelectedPresetPath();
            if (!p.empty()) {                                   // выбранный для оверлея пресет применяется сразу
                ApplyPresetToOverlay(p);
                EdSetStatus(TR(L"Пресет выбран: ") + p + L" (" + EdApplyNote() + L")");
            }
        } else if (nh->idFrom == ID_E_PARLIST) {
            if (nh->code == LVN_ITEMCHANGED) {
                NMLISTVIEW* p = (NMLISTVIEW*)l;
                if ((p->uChanged & LVIF_STATE) && (p->uNewState & LVIS_SELECTED)) EdLoadParamPanel(EdSelParam());
            } else if (nh->code == LVN_KEYDOWN) {
                WORD vk = ((NMLVKEYDOWN*)l)->wVKey;
                int idx = EdSelParam();
                if (idx >= 0 && (vk == VK_LEFT || vk == VK_RIGHT))
                    EdSetParam(idx, EdValue(g_edParams[idx]) + (vk == VK_RIGHT ? 1 : -1) * g_edParams[idx].step);
            }
        }
        return 0;
    }

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY: {
        EdSaveLayout();                                         // края таблиц, ширины столбцов и вид сохраняются сами
        KillTimer(hwnd, kEdApplyTimer);
        KillTimer(hwnd, kEdTopTimer);
        g_edWnd = nullptr;
        g_edWaitKey = false;
        g_edDragT = -1;
        g_edChain.clear();                                      // цепочка не сохраняется при закрытии
        g_edUser.clear();
        g_edPresetVals.clear();
        g_edParams.clear();
        g_edMerged = SPreset();
        g_edTargetFile.clear();
        g_edSeq = 0;
        g_ed = EdUi();
        if (g_edFont) { DeleteObject(g_edFont); g_edFont = nullptr; }
        if (g_edBrBg) { DeleteObject(g_edBrBg); g_edBrBg = nullptr; }
        EdRestoreAfterClose();                                  // вернуть игру, лаунчер и оверлей
        return 0;
    }
    }
    return DefWindowProcW(hwnd, m, w, l);
}

static void OpenShaderEditor(HWND gameWnd) {
    if (g_edWnd.load()) { ForceForeground(g_edWnd.load()); return; }

    // Окно игры: из игры (клавиша вызова) или, при открытии кнопкой «Шейдеры», игра с работающим оверлеем.
    bool fromGame = gameWnd && IsWindow(gameWnd);
    HWND tgt = fromGame ? gameWnd : (g_ovActive.load() ? g_ovTarget.load() : nullptr);
    g_edTarget = (tgt && IsWindow(tgt)) ? tgt : nullptr;

    // Монитор и рабочая область (без панели задач Windows) определяются ДО сворачивания игры.
    HWND ref = g_edTarget ? g_edTarget : g_hwnd;
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromWindow(ref, MONITOR_DEFAULTTONEAREST), &mi))
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    g_edRect = mi.rcWork;

    wchar_t gtitle[128] = {};
    if (g_edTarget) GetWindowTextW(g_edTarget, gtitle, ARRAYSIZE(gtitle));
    Log(L"Редактор шейдеров: открытие (%ls; окно игры 0x%p «%ls»; оверлей %ls; рабочая область %d,%d-%d,%d)",
        fromGame ? L"из игры" : L"из лаунчера", (void*)g_edTarget, gtitle, g_ovActive.load() ? L"работал" : L"не работал",
        (int)g_edRect.left, (int)g_edRect.top, (int)g_edRect.right, (int)g_edRect.bottom);

    // 1. оверлей выключается полностью; что было - запоминаем, чтобы вернуть после закрытия редактора
    g_edPending.clear();
    g_edResume = g_ovActive.load();
    {
        std::lock_guard<std::mutex> lk(g_ovMutex);
        g_edResumePreset = g_ovLastPreset;
        g_edResumeSrc = g_ovLastSrc;
    }
    if (g_ovActive.load()) StopOverlay();

    // 2. игра сворачивается (только если редактор вызван из игры)
    g_edGameMinimized = false;
    if (fromGame && g_edTarget) {
        ShowWindowAsync(g_edTarget, SW_MINIMIZE);
        g_edGameMinimized = true;
    }

    // 3. редактор - дочернее окно лаунчера: если лаунчер свёрнут, его нужно развернуть (иначе окно скроется вместе с ним)
    g_edLauncherWasMin = g_hwnd && IsIconic(g_hwnd);
    if (g_edLauncherWasMin) ShowWindow(g_hwnd, SW_RESTORE);

    HWND h = CreateWindowExW(0, L"GLShaderEditor", TR(L"Редактор шейдеров"), WS_POPUP | WS_CLIPCHILDREN,
                             g_edRect.left, g_edRect.top, g_edRect.right - g_edRect.left,
                             g_edRect.bottom - g_edRect.top, g_hwnd, nullptr, g_hInst, nullptr);
    if (!h) {
        Log(L"Редактор шейдеров: CreateWindowEx не удалось, ошибка %lu", GetLastError());
        EdRestoreAfterClose();                                   // вернуть игру и оверлей как было
        Warn(TR(L"Не удалось открыть редактор шейдеров."));
        return;
    }
    // Окно непрозрачное (как остальные окна лаунчера). Оверлея на экране уже нет, поэтому
    // ни прозрачность, ни исключение из захвата не нужны.
    EdLayout();
    for (int t = 0; t < 4; ++t) EdApplyColumns(t, false);        // сохранённые ширины столбцов
    EdScanAll();
    EdShowTab(0);
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);
    ForceForeground(h);
    Log(L"Редактор шейдеров: окно показано");
}

// клавиши в окне редактора: Esc закрывает, Enter в поле значения применяет, выбор клавиши вызова
static bool EditorHandleKeyMsg(const MSG& msg) {
    HWND ew = g_edWnd.load();
    if (!ew) return false;
    bool inEd = msg.hwnd == ew || IsChild(ew, msg.hwnd);
    if (!inEd) return false;
    if (g_edWaitKey) {
        bool isKey = msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN ||
                     (msg.message == WM_KEYUP && msg.wParam == VK_SNAPSHOT);
        if (isKey) {
            UINT vk = (UINT)msg.wParam;
            if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return true;
            UINT mods = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0) |
                        (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0);
            g_edWaitKey = false;
            if (!(vk == VK_ESCAPE && mods == 0)) { g_edKey = vk; g_edMods = mods; SettingsSave(); }
            SetWindowTextW(g_ed.bKey, KeyBtnText(g_edKey, g_edMods).c_str());
            return true;
        }
        if (msg.message == WM_CHAR || msg.message == WM_SYSCHAR || msg.message == WM_KEYUP ||
            msg.message == WM_SYSKEYUP) return true;
        return false;
    }
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
        PostMessageW(ew, WM_CLOSE, 0, 0);
        return true;
    }
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && msg.hwnd == g_ed.value) {
        int idx = EdSelParam();
        if (idx >= 0) {
            std::wstring t = Trim(GetText(g_ed.value));
            for (auto& c : t) if (c == L',') c = L'.';
            wchar_t* endp = nullptr;
            double v = wcstod(t.c_str(), &endp);
            if (endp != t.c_str()) EdSetParam(idx, (float)v);
        }
        return true;
    }
    return false;
}

// ----------------------------------------------------------------------------
//  Запуск игры
// ----------------------------------------------------------------------------
static void LaunchGame(const std::wstring& id) {
    Game* g = FindGame(id);
    if (!g) return;
    if (!FileExists(g->path)) {
        Warn(TR(L"Файл не найден:\n") + g->path + TR(L"\n\nНажмите «Изменить» и укажите новый путь."));
        return;
    }
    std::wstring ext = FileExt(g->path);
    std::wstring dir = FileDir(g->path);
    // у ярлыков своя рабочая папка, для остальных используем папку файла
    const wchar_t* wd = (ext == L".lnk" || ext == L".url") ? nullptr : dir.c_str();

    // по папке программы потом узнаём процессы и окна игры (шейдер, скриншоты)
    std::wstring exe = ext == L".exe" ? g->path : (ext == L".lnk" ? ResolveShortcut(g->path) : std::wstring());
    std::wstring gameDir = exe.empty() ? std::wstring() : FileDir(exe);
    std::set<HWND> baseline;
    if (gameDir.empty()) EnumWindows(BaselineEnumProc, (LPARAM)&baseline);   // что было открыто до запуска

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = g_hwnd;
    sei.lpVerb = L"open";
    sei.lpFile = g->path.c_str();
    sei.lpParameters = g->args.empty() ? nullptr : g->args.c_str();
    sei.lpDirectory = wd;
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        wchar_t buf[96];
        swprintf_s(buf, TR(L"Не удалось запустить (код ошибки %lu)."), GetLastError());
        Warn(buf);
        return;
    }
    DWORD pid = 0;
    if (sei.hProcess) {
        pid = GetProcessId(sei.hProcess);
        CloseHandle(sei.hProcess);
    }

    // какая игра сейчас запущена - в её папку попадут скриншоты
    g_capGameId = g->id;
    g_capPid = pid;
    g_capDir = gameDir;
    g_capWnd = nullptr;

    std::wstring preset;
    if (g->useShader) {                              // шейдер RetroArch поверх окна игры
        preset = !g->shader.empty() ? g->shader : g_defaultShader;
        if (preset.empty()) Warn(TR(L"Для этой игры включён шейдер, но пресет не выбран."));
    }
    bool indirect = (pid == 0 && gameDir.empty());   // Steam, .url и т.п.: окно ищем как «новое»
    if (!preset.empty() || indirect) {
        FinderArgs a;
        a.pid = pid;
        a.gameDir = gameDir;
        a.preset = preset;
        a.srcMode = g->ownSrc ? g->srcMode : g_shaderSrc;      // у игры свой источник или общий
        a.useBaseline = indirect;
        if (indirect) a.baseline = baseline;
        std::thread(FinderThread, a).detach();
    }
}

// ----------------------------------------------------------------------------
//  Категории
// ----------------------------------------------------------------------------
// категория, выбранная в списке прямо сейчас (не полагаемся только на g_curCat)
static std::wstring SelectedCatKey() {
    int i = (int)SendMessageW(g_catList, LB_GETCURSEL, 0, 0);
    if (i >= 0 && i < (int)g_catKeys.size()) return g_catKeys[i];
    return g_curCat;
}

static void UpdateCatButtons() {
    EnableWindow(g_btnCatRename, TRUE);          // кнопки не блокируются: если выбрана не та строка - подскажем
    EnableWindow(g_btnCatDelete, TRUE);
}

static void RefreshCategories(std::wstring selectId) {
    g_rebuilding = true;
    SendMessageW(g_catList, LB_RESETCONTENT, 0, 0);
    g_catKeys.clear();

    auto add = [&](const std::wstring& key, const std::wstring& title) {
        std::wstring t = title + L"  (" + std::to_wstring(GamesIn(key).size()) + L")";
        SendMessageW(g_catList, LB_ADDSTRING, 0, (LPARAM)t.c_str());
        g_catKeys.push_back(key);
    };
    add(kAll, TR(kAllTitle));
    for (const auto& c : g_cats) add(c, c);
    if (!GamesIn(kUncat).empty()) add(kUncat, TR(kUncatTitle));

    int sel = 0;
    for (size_t i = 0; i < g_catKeys.size(); ++i)
        if (g_catKeys[i] == g_curCat) sel = (int)i;
    SendMessageW(g_catList, LB_SETCURSEL, sel, 0);
    g_curCat = g_catKeys[sel];
    g_rebuilding = false;

    UpdateCatButtons();
    RefreshGames(selectId);
}

static void OnCatSelChange() {
    int i = (int)SendMessageW(g_catList, LB_GETCURSEL, 0, 0);
    if (i < 0 || i >= (int)g_catKeys.size()) return;
    g_curCat = g_catKeys[i];
    UpdateCatButtons();
    RefreshGames(L"");
}

static void AddCategory() {
    std::wstring name;
    if (!InputDialog(TR(L"Новая категория"), TR(L"Название категории:"), L"", name)) return;
    std::wstring err = ValidateCat(name, L"");
    if (!err.empty()) { Warn(err); return; }
    g_cats.push_back(name);
    LibSave();
    g_curCat = name;
    RefreshCategories(L"");
}

static void RenameCategory() {
    std::wstring old = SelectedCatKey(), name;
    if (!IsRealCat(old)) {
        Warn(TR(L"Выберите в списке категорию, которую нужно переименовать.\n(«Все игры» и «Без категории» переименовать нельзя.)"));
        return;
    }
    g_curCat = old;
    if (!InputDialog(TR(L"Переименовать категорию"), TR(L"Новое название:"), old, name)) return;
    if (name == old) return;
    std::wstring err = ValidateCat(name, old);
    if (!err.empty()) { Warn(err); return; }
    for (auto& c : g_cats) if (c == old) c = name;
    for (auto& g : g_games) if (g.category == old) g.category = name;
    LibSave();
    g_curCat = name;
    RefreshCategories(L"");
}

static void DeleteCategory() {
    std::wstring cat = SelectedCatKey();
    if (!IsRealCat(cat)) {
        Warn(TR(L"Выберите в списке категорию, которую нужно удалить.\n(«Все игры» и «Без категории» удалить нельзя.)"));
        return;
    }
    g_curCat = cat;
    size_t n = GamesIn(cat).size();
    std::wstring text = TR(L"Удалить категорию «") + cat + std::wstring(RQ()) + L"?";
    if (n) text += TR(L"\n\nИгры (") + std::to_wstring(n) + TR(L") не удаляются: они останутся в «") +
                   std::wstring(TR(kAllTitle)) + TR(L"» без категории.");
    if (MessageBoxW(g_hwnd, text.c_str(), kAppTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    g_cats.erase(std::remove(g_cats.begin(), g_cats.end(), cat), g_cats.end());
    for (auto& g : g_games) if (g.category == cat) g.category.clear();
    LibSave();
    g_curCat = kAll;
    RefreshCategories(L"");
}

// ----------------------------------------------------------------------------
//  Перетаскивание категорий мышью (изменение порядка в списке)
// ----------------------------------------------------------------------------
// номер строки списка под координатой y (clampIt = привязать к существующим строкам)
static int CatIndexAtY(HWND h, int y, bool clampIt) {
    int count = (int)SendMessageW(h, LB_GETCOUNT, 0, 0);
    int ih = (int)SendMessageW(h, LB_GETITEMHEIGHT, 0, 0);
    if (count <= 0 || ih <= 0) return -1;
    int top = (int)SendMessageW(h, LB_GETTOPINDEX, 0, 0);
    int d = y >= 0 ? y / ih : -((-y + ih - 1) / ih);
    int idx = top + d;
    if (clampIt) return IMax(0, IMin(idx, count - 1));
    return (idx >= 0 && idx < count) ? idx : -1;
}

// from / to - номера в g_cats; to = итоговая позиция после переноса
static void MoveCategory(int from, int to) {
    int n = (int)g_cats.size();
    if (from < 0 || to < 0 || from >= n || to >= n || from == to) return;
    std::wstring name = g_cats[from];
    g_cats.erase(g_cats.begin() + from);
    g_cats.insert(g_cats.begin() + to, name);
    LibSave();
    g_curCat = name;
    RefreshCategories(L"");
}

static void CatDragReset(HWND h) {
    bool was = g_catDragging;
    g_catPress = g_catDragging = false;
    g_catDragFrom = g_catDragTarget = -1;
    if (was) InvalidateRect(h, nullptr, FALSE);
}

static LRESULT CALLBACK CatListSubclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    switch (m) {
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
        int idx = CatIndexAtY(h, y, false);
        LRESULT r = DefSubclassProc(h, m, w, l);            // обычный выбор строки
        if (idx >= 1 && idx <= (int)g_cats.size()) {        // тянуть можно только свои категории
            g_catPress = true;
            g_catDragging = false;
            g_catDragFrom = g_catDragTarget = idx;
            g_catPressPt.x = x;
            g_catPressPt.y = y;
            SetCapture(h);
        }
        return r;
    }
    case WM_MOUSEMOVE:
        if (g_catPress) {
            int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
            if (!g_catDragging && (abs(x - g_catPressPt.x) > 4 || abs(y - g_catPressPt.y) > 4))
                g_catDragging = true;
            if (g_catDragging) {
                RECT rc;
                GetClientRect(h, &rc);
                int top = (int)SendMessageW(h, LB_GETTOPINDEX, 0, 0);
                if (y < S(10)) SendMessageW(h, LB_SETTOPINDEX, IMax(0, top - 1), 0);          // автопрокрутка
                else if (y > rc.bottom - S(10)) SendMessageW(h, LB_SETTOPINDEX, top + 1, 0);
                int t = IMax(1, IMin(CatIndexAtY(h, y, true), (int)g_cats.size()));
                if (t != g_catDragTarget) {
                    g_catDragTarget = t;
                    InvalidateRect(h, nullptr, FALSE);
                }
                SetCursor(LoadCursor(nullptr, IDC_SIZENS));
                return 0;                                   // пока тянем, список не меняет выделение
            }
        }
        break;
    case WM_LBUTTONUP: {
        bool was = g_catDragging;
        int from = g_catDragFrom, to = g_catDragTarget;
        CatDragReset(h);
        LRESULT r = DefSubclassProc(h, m, w, l);
        if (GetCapture() == h) ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (was) {
            MoveCategory(from - 1, to - 1);
        } else {                                            // на случай потерянного уведомления - сверяем выбор
            int i = (int)SendMessageW(h, LB_GETCURSEL, 0, 0);
            if (i >= 0 && i < (int)g_catKeys.size() && g_catKeys[i] != g_curCat) OnCatSelChange();
        }
        return r;
    }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE && g_catPress) {                 // отмена перетаскивания
            CatDragReset(h);
            if (GetCapture() == h) ReleaseCapture();
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        if (g_catPress && (HWND)l != h) CatDragReset(h);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, CatListSubclass, id);
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

// ----------------------------------------------------------------------------
//  Игры
// ----------------------------------------------------------------------------
// Значки игр хранятся у нас самих (HICON), а не как индексы в системном списке значков Windows.
// Раньше индексы кэшировались, а системный кэш значков со временем перестраивался (смена разрешения
// игрой, обновление оболочки, нехватка кэша) - индексы начинали указывать «в пустоту», и вместо значков
// появлялись чёрные квадраты. Теперь значок получен один раз и не может измениться.
static std::map<std::wstring, int> g_iconCache;       // ключ (путь или тип файла) -> номер в g_iconHandles
static std::vector<HICON> g_iconHandles;
static int g_iconW = 32, g_iconH = 32;

static int IconIndexFor(const std::wstring& path) {
    bool exists = FileExists(path);
    std::wstring key = exists ? path : (L"?missing:" + FileExt(path));
    auto it = g_iconCache.find(key);
    if (it != g_iconCache.end()) return it->second;

    HICON hi = nullptr;
    SHFILEINFOW sfi = {};
    UINT flags = SHGFI_ICON | SHGFI_LARGEICON | (exists ? 0 : SHGFI_USEFILEATTRIBUTES);
    if (SHGetFileInfoW(path.c_str(), exists ? 0 : FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), flags) && sfi.hIcon)
        hi = sfi.hIcon;
    if (!hi) {
        Log(L"Значок: не получен для %ls (ошибка %lu), использую стандартный", path.c_str(), GetLastError());
        hi = CopyIcon(LoadIcon(nullptr, IDI_APPLICATION));
    }
    int idx = (int)g_iconHandles.size();
    g_iconHandles.push_back(hi);
    g_iconCache[key] = idx;
    return idx;
}

static void RefreshGamesImpl(std::wstring selectId) {
    auto games = GamesIn(g_curCat);
    std::wstring want = selectId.empty() ? g_curGameId : selectId;

    g_rebuilding = true;
    ListView_DeleteAllItems(g_gameList);
    g_listIds.clear();
    g_listMissing.clear();
    int target = games.empty() ? -1 : 0;
    for (size_t i = 0; i < games.size(); ++i) {
        const Game* g = games[i];
        LVITEMW it = {};
        it.mask = LVIF_TEXT | LVIF_IMAGE;
        it.iItem = (int)i;
        it.pszText = const_cast<LPWSTR>(g->name.c_str());
        it.iImage = IconIndexFor(g->path);
        ListView_InsertItem(g_gameList, &it);
        g_listIds.push_back(g->id);
        g_listMissing.push_back(FileExists(g->path) ? 0 : 1);
        if (g->id == want) target = (int)i;
    }
    if (target >= 0)
        ListView_SetItemState(g_gameList, target, LVIS_SELECTED | LVIS_FOCUSED,
                              LVIS_SELECTED | LVIS_FOCUSED);
    g_rebuilding = false;

    SetWindowTextW(g_hdrGames, (TR(L"Игры — ") + CatTitle(g_curCat)).c_str());
    ShowGame(target >= 0 ? g_listIds[target] : std::wstring());
}

// Пока строится список, Windows может обработать новые клики (например, во время запроса иконок у оболочки).
// Вложенная пересборка перемешивала игры разных категорий, поэтому повторный вход откладывается:
// список перестраивается заново уже по актуальной категории.
static bool g_inRefreshGames = false, g_refreshGamesAgain = false;
static void RefreshGames(std::wstring selectId) {
    if (g_inRefreshGames) { g_refreshGamesAgain = true; return; }
    g_inRefreshGames = true;
    do {
        g_refreshGamesAgain = false;
        RefreshGamesImpl(selectId);
        selectId.clear();
    } while (g_refreshGamesAgain);
    g_inRefreshGames = false;
}

static void AddGame() {
    GameForm f;
    if (!GameDialog(nullptr, IsRealCat(g_curCat) ? g_curCat : L"", f)) return;
    Game g;
    g.id = RandomId();
    g.name = f.name; g.path = f.path; g.args = f.args; g.category = f.category;
    g.useShader = f.useShader; g.shader = f.shader;
    g.ownSrc = f.ownSrc; g.srcMode = f.srcMode;
    g_games.push_back(g);
    LibSave();
    RefreshCategories(g.id);
}

static void AddGamesFromPaths(const std::vector<std::wstring>& paths) {
    std::wstring last;
    for (const auto& p : paths) {
        if (!FileExists(p)) continue;
        Game g;
        g.id = RandomId();
        g.name = FileStem(p);
        g.path = p;
        g.category = IsRealCat(g_curCat) ? g_curCat : L"";
        g_games.push_back(g);
        last = g.id;
    }
    if (last.empty()) return;
    LibSave();
    RefreshCategories(last);
}

static void EditGame() {
    Game* g = FindGame(g_curGameId);
    if (!g) return;
    GameForm init, f;
    init.name = g->name; init.path = g->path; init.args = g->args; init.category = g->category;
    init.useShader = g->useShader; init.shader = g->shader;
    init.ownSrc = g->ownSrc; init.srcMode = g->srcMode;
    if (!GameDialog(&init, L"", f)) return;
    g = FindGame(g_curGameId);                   // указатель мог устареть
    if (!g) return;
    g->name = f.name; g->path = f.path; g->args = f.args; g->category = f.category;
    g->useShader = f.useShader; g->shader = f.shader;
    g->ownSrc = f.ownSrc; g->srcMode = f.srcMode;
    SyncShotFolder(*g);                          // папка скриншотов следует за названием игры
    bool moveFailed = g_lastShotFolderMoveFailed;
    LibSave();
    RefreshCategories(g_curGameId);
    if (moveFailed)
        Warn(TR(L"Не удалось полностью переименовать папку скриншотов (возможно, она открыта в Проводнике или другой программе).\n"
             L"Закройте её и сохраните название игры ещё раз - папка будет переименована."));
}

static void MoveGame(const std::wstring& category) {
    Game* g = FindGame(g_curGameId);
    if (!g) return;
    g->category = category;
    LibSave();
    RefreshCategories(g_curGameId);
}

static void DeleteGame() {
    Game* g = FindGame(g_curGameId);
    if (!g) return;
    std::wstring text = TR(L"Удалить «") + g->name + TR(L"» из меню?\n\n"
                        L"Сама игра на диске не удаляется: пропадут только запись и скриншоты.");
    if (MessageBoxW(g_hwnd, text.c_str(), kAppTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) return;

    KillTimer(g_hwnd, kTimerDesc);
    g_descDirty = false;
    std::wstring id = g->id;
    {
        std::wstring folder = ShotFolderOf(*g);
        if (!folder.empty()) DeleteDirTree(g_shotsDir + L"\\" + folder);
    }
    g_games.erase(std::remove_if(g_games.begin(), g_games.end(),
                                 [&](const Game& x) { return x.id == id; }), g_games.end());
    g_curGameId.clear();
    LibSave();
    RefreshCategories(L"");
}

// ----------------------------------------------------------------------------
//  Правая колонка: описание и скриншоты
// ----------------------------------------------------------------------------
static void FlushDesc() {
    KillTimer(g_hwnd, kTimerDesc);
    if (!g_descDirty) return;
    g_descDirty = false;
    Game* g = FindGame(g_curGameId);
    if (!g) return;
    std::wstring t = GetText(g_desc);
    t.erase(std::remove(t.begin(), t.end(), L'\r'), t.end());
    g->desc = t;
    LibSave();
}

static void ShowGameImpl(std::wstring id) {
    FlushDesc();
    g_curGameId = id;
    Game* g = FindGame(id);
    bool has = g != nullptr;

    g_loading = true;
    SetWindowTextW(g_title, has ? g->name.c_str() : TR(L"Выберите игру"));
    SetWindowTextW(g_desc, has ? ToCRLF(g->desc).c_str() : L"");
    g_loading = false;
    g_descDirty = false;

    EnableWindow(g_btnLaunch, has);
    EnableWindow(g_desc, has);
    EnableWindow(g_thumbs, has);
    EnableWindow(g_btnShotAdd, has);
    EnableWindow(g_btnShotPaste, has);
    EnableWindow(g_btnShotDelete, has);
    LoadShots(-1);
}

static bool g_inShowGame = false, g_showGameAgain = false;
static std::wstring g_showGameAgainId;
static void ShowGame(std::wstring id) {
    if (g_inShowGame) { g_showGameAgain = true; g_showGameAgainId = id; return; }
    g_inShowGame = true;
    for (;;) {
        g_showGameAgain = false;
        ShowGameImpl(id);
        if (!g_showGameAgain) break;
        id = g_showGameAgainId;
    }
    g_inShowGame = false;
}

static void ShowPreview(int sel) {
    Game* g = FindGame(g_curGameId);
    if (g && sel >= 0 && sel < (int)g->shots.size()) {
        g_previewBmp = LoadBitmapCopy(ShotPath(g->shots[sel]));
        g_previewText = g_previewBmp ? L"" : TR(L"Не удалось открыть изображение");
    } else {
        g_previewBmp.reset();
        g_previewText = g ? TR(L"Скриншотов пока нет\nДобавьте кнопкой ниже или перетащите файлы сюда") : L"";
    }
    InvalidateRect(g_preview, nullptr, FALSE);
}

static void LoadShots(int selectIdx) {
    Game* g = FindGame(g_curGameId);
    int n = g ? (int)g->shots.size() : 0;

    g_rebuilding = true;
    ListView_DeleteAllItems(g_thumbs);

    HIMAGELIST hil = nullptr;
    if (n > 0) {
        hil = ImageList_Create(g_thW, g_thH, ILC_COLOR32, n, 4);
        for (int i = 0; i < n; ++i) {
            HBITMAP hb = MakeThumb(ShotPath(g->shots[i]), g_thW, g_thH);
            ImageList_Add(hil, hb, nullptr);
            DeleteObject(hb);
        }
    }
    HIMAGELIST old = ListView_SetImageList(g_thumbs, hil, LVSIL_SMALL);
    if (old) ImageList_Destroy(old);
    ListView_SetColumnWidth(g_thumbs, 0, g_thW + S(14));

    for (int i = 0; i < n; ++i) {
        LVITEMW it = {};
        it.mask = LVIF_TEXT | LVIF_IMAGE;
        it.iItem = i;
        it.iImage = i;
        it.pszText = const_cast<LPWSTR>(L"");
        ListView_InsertItem(g_thumbs, &it);
    }
    int sel = (selectIdx >= 0 && selectIdx < n) ? selectIdx : (n > 0 ? 0 : -1);
    if (sel >= 0) {
        ListView_SetItemState(g_thumbs, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g_thumbs, sel, FALSE);
    }
    g_rebuilding = false;
    ShowPreview(sel);
}

static void AddShotPaths(const std::vector<std::wstring>& paths) {
    Game* g = FindGame(g_curGameId);
    if (!g) return;
    bool any = false;
    for (const auto& p : paths) {
        std::wstring ext = FileExt(p);
        if (!FileExists(p) || !IsImageExt(ext)) continue;
        std::wstring rel = NewShotRel(g, ext);
        if (CopyFileW(p.c_str(), ShotPath(rel).c_str(), FALSE)) {
            g->shots.push_back(rel);
            any = true;
        }
    }
    if (!any) return;
    LibSave();
    LoadShots((int)g->shots.size() - 1);
}

static void AddShotsDialog() {
    if (!FindGame(g_curGameId)) return;
    std::vector<wchar_t> buf(65536, L'\0');
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = kFilterImages;
    ofn.lpstrFile = buf.data();
    ofn.nMaxFile = (DWORD)buf.size();
    ofn.lpstrTitle = TR(L"Выберите скриншоты");
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
                OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;

    std::vector<std::wstring> paths;
    const wchar_t* p = buf.data();
    std::wstring first = p;
    p += first.size() + 1;
    if (*p == 0) {
        paths.push_back(first);                    // выбран один файл
    } else {                                       // папка + несколько имён
        if (!first.empty() && first.back() != L'\\') first += L'\\';
        while (*p) {
            std::wstring f = p;
            paths.push_back(first + f);
            p += f.size() + 1;
        }
    }
    AddShotPaths(paths);
}

static void PasteShot() {
    Game* g = FindGame(g_curGameId);
    if (!g) return;
    if (!IsClipboardFormatAvailable(CF_BITMAP)) {
        MessageBoxW(g_hwnd,
                    TR(L"В буфере обмена нет изображения.\n"
                    L"Сделайте скриншот (например, Win+Shift+S) и попробуйте снова."),
                    kAppTitle, MB_ICONINFORMATION);
        return;
    }
    if (!OpenClipboard(g_hwnd)) return;
    bool saved = false;
    std::wstring rel;
    HBITMAP hb = (HBITMAP)GetClipboardData(CF_BITMAP);
    if (hb) {
        Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromHBITMAP(hb, nullptr);
        if (bmp) {
            rel = NewShotRel(g, L".png");
            CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
            saved = bmp->Save(ShotPath(rel).c_str(), &png, nullptr) == Gdiplus::Ok;
            delete bmp;
        }
    }
    CloseClipboard();
    if (!saved) { Warn(TR(L"Не удалось сохранить изображение из буфера обмена.")); return; }
    g->shots.push_back(rel);
    LibSave();
    LoadShots((int)g->shots.size() - 1);
}

static void RemoveShot() {
    Game* g = FindGame(g_curGameId);
    if (!g) return;
    int idx = ListView_GetNextItem(g_thumbs, -1, LVNI_SELECTED);
    if (idx < 0 || idx >= (int)g->shots.size()) return;
    std::wstring folder = ShotFolderOf(*g);
    DeleteFileW(ShotPath(g->shots[idx]).c_str());
    g->shots.erase(g->shots.begin() + idx);
    if (g->shots.empty()) {
        if (!folder.empty()) RemoveDirectoryW((g_shotsDir + L"\\" + folder).c_str());   // пустую папку убираем
    } else {
        RenumberShots(*g);                                                             // screen_1, screen_2, ... без дыр
    }
    LibSave();
    LoadShots(IMin(idx, (int)g->shots.size() - 1));
}

// ----------------------------------------------------------------------------
//  Подкласс для приёма файлов, перетаскиваемых в списки
// ----------------------------------------------------------------------------
static LRESULT CALLBACK DropSubclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (m == WM_DROPFILES) {
        auto paths = DropPaths((HDROP)w);
        if (id == ID_GAMELIST) AddGamesFromPaths(paths);
        else if (id == ID_THUMBS) AddShotPaths(paths);
        return 0;
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(h, DropSubclass, id);
    return DefSubclassProc(h, m, w, l);
}

// ----------------------------------------------------------------------------
//  Поддержка геймпадов (XInput / DirectInput): опрос, пресеты .cfg, управление окнами,
//  страница «Настройки геймпада»
// ----------------------------------------------------------------------------
#include "GamepadSupport.inl"

// ----------------------------------------------------------------------------
//  Смена языка у уже созданных окон (после «ОК» в настройках)
//  Тексты, заданные при создании окон, ищутся в таблице переводов (русский или английский вариант)
//  и заменяются на текст выбранного языка. Содержимое полей ввода и списков - данные пользователя,
//  оно не трогается; списки категорий/игр перестраиваются отдельно.
// ----------------------------------------------------------------------------
static const wchar_t* LangRuKey(const std::wstring& text) {
    const auto& m = LangToRu();
    auto it = m.find(text);
    return it != m.end() ? it->second : nullptr;
}

static void RetranslateOne(HWND h) {
    wchar_t cls[40] = {};
    GetClassNameW(h, cls, 40);
    if (!lstrcmpiW(cls, L"Edit") || !lstrcmpiW(cls, L"ListBox")) return;

    if (!lstrcmpiW(cls, L"ComboBox")) {                      // пункты выпадающих списков
        int n = (int)SendMessageW(h, CB_GETCOUNT, 0, 0);
        int sel = (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
        bool changed = false;
        for (int i = 0; i < n; ++i) {
            int len = (int)SendMessageW(h, CB_GETLBTEXTLEN, i, 0);
            if (len <= 0 || len > 1000) continue;
            std::wstring t((size_t)len + 1, L'\0');
            SendMessageW(h, CB_GETLBTEXT, i, (LPARAM)&t[0]);
            t.resize((size_t)len);
            const wchar_t* ru = LangRuKey(t);
            if (!ru) continue;
            const wchar_t* nt = TR(ru);
            if (t == nt) continue;
            LRESULT data = SendMessageW(h, CB_GETITEMDATA, i, 0);
            SendMessageW(h, CB_DELETESTRING, i, 0);
            SendMessageW(h, CB_INSERTSTRING, i, (LPARAM)nt);
            SendMessageW(h, CB_SETITEMDATA, i, data);
            changed = true;
        }
        if (changed) SendMessageW(h, CB_SETCURSEL, sel, 0);
        return;
    }

    if (!lstrcmpiW(cls, L"SysListView32")) {                 // заголовки столбцов таблиц
        HWND hdr = ListView_GetHeader(h);
        int n = hdr ? Header_GetItemCount(hdr) : 0;
        for (int i = 0; i < n; ++i) {
            wchar_t buf[256] = {};
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT;
            col.pszText = buf;
            col.cchTextMax = 256;
            if (!ListView_GetColumn(h, i, &col)) continue;
            const wchar_t* ru = LangRuKey(buf);
            if (!ru) continue;
            const wchar_t* nt = TR(ru);
            if (lstrcmpW(buf, nt) == 0) continue;
            col.mask = LVCF_TEXT;
            col.pszText = const_cast<LPWSTR>(nt);
            ListView_SetColumn(h, i, &col);
        }
        return;
    }

    wchar_t buf[2048] = {};                                  // кнопки, подписи, заголовки окон
    GetWindowTextW(h, buf, 2048);
    if (!buf[0]) return;
    const wchar_t* ru = LangRuKey(buf);
    if (!ru) return;
    const wchar_t* nt = TR(ru);
    if (lstrcmpW(buf, nt) != 0) SetWindowTextW(h, nt);
}

static BOOL CALLBACK RetranslateEnumProc(HWND h, LPARAM) {
    RetranslateOne(h);
    return TRUE;
}

static void RetranslateTree(HWND root) {
    if (!root || !IsWindow(root)) return;
    RetranslateOne(root);
    EnumChildWindows(root, RetranslateEnumProc, 0);
    RedrawWindow(root, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
}

static void LanguageChanged() {
    RetranslateTree(g_hwnd);
    HWND ed = g_edWnd.load();
    if (ed && IsWindow(ed)) {                                // открытый редактор шейдеров
        RetranslateTree(ed);
        if (g_ed.pList && IsWindow(g_ed.pList)) EdScanAll();
    }
    if (g_pp.wnd && IsWindow(g_pp.wnd)) {                    // открытая страница «Настройки геймпада»
        RetranslateTree(g_pp.wnd);
        PadPageRefreshAll();
    }
    RefreshCategories(g_curGameId);                          // категории, игры, заголовки колонок
}

// ----------------------------------------------------------------------------
//  Главное окно
// ----------------------------------------------------------------------------
static void Layout(HWND hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int W = rc.right, H = rc.bottom;
    const int M = S(8), G = S(8), HDR = IMax(S(22), g_fontH + S(8)), BH = IMax(S(28), g_fontH + S(14)), BG = S(4);

    // ограничения на ширину колонок
    const int min1 = S(150), min2 = S(220), minR = S(380);
    int avail = W - 2 * M - 2 * G;
    g_w1 = IMax(g_pref1, min1);
    g_w2 = g_pref2;
    g_w2 = IMax(g_w2, min2);
    if (g_w1 + g_w2 + minR > avail) {
        int over = g_w1 + g_w2 + minR - avail;
        int c2 = IMin(over, g_w2 - min2);
        g_w2 -= c2; over -= c2;
        int c1 = IMin(over, g_w1 - min1);
        g_w1 -= c1;
    }
    int x1 = M, x2 = x1 + g_w1 + G, x3 = x2 + g_w2 + G, w3 = W - M - x3;

    // --- колонка 1: категории ---
    int yBtn2 = H - M - BH, yBtn1 = yBtn2 - BG - BH;
    int top = M + HDR + S(4);
    MoveWindow(g_hdrCats, x1, M, g_w1, HDR, TRUE);
    int yL3 = yBtn2, yL2 = yBtn1, yL1 = yBtn1 - BG - BH;     // левая колонка: три ряда кнопок
    MoveWindow(g_catList, x1, top, g_w1, IMax(yL1 - S(6) - top, 10), TRUE);
    MoveWindow(g_btnCatAdd, x1, yL1, g_w1, BH, TRUE);
    int hw = (g_w1 - BG) / 2;
    MoveWindow(g_btnCatRename, x1, yL2, hw, BH, TRUE);
    MoveWindow(g_btnCatDelete, x1 + hw + BG, yL2, g_w1 - hw - BG, BH, TRUE);
    MoveWindow(g_btnSettings, x1, yL3, g_w1, BH, TRUE);

    // --- колонка 2: игры ---
    int hintH = IMax(S(34), g_fontH * 2 + S(6));
    int yHint = yBtn1 - S(6) - hintH;
    MoveWindow(g_hdrGames, x2, M, g_w2, HDR, TRUE);
    MoveWindow(g_gameList, x2, top, g_w2, IMax(yHint - S(4) - top, 10), TRUE);
    RECT lr;
    GetClientRect(g_gameList, &lr);
    ListView_SetColumnWidth(g_gameList, 0, IMax(lr.right - GetSystemMetrics(SM_CXVSCROLL) - 2, 50));
    MoveWindow(g_hint, x2, yHint, g_w2, hintH, TRUE);
    MoveWindow(g_btnGameAdd, x2, yBtn1, g_w2, BH, TRUE);
    int hw2 = (g_w2 - BG) / 2;
    MoveWindow(g_btnGameEdit, x2, yBtn2, hw2, BH, TRUE);
    MoveWindow(g_btnGameDelete, x2 + hw2 + BG, yBtn2, g_w2 - hw2 - BG, BH, TRUE);

    // --- колонка 3: описание и скриншоты ---
    int titleH = IMax(S(36), g_titleH + S(8)), launchW = FS(140);
    MoveWindow(g_title, x3, M, IMax(w3 - launchW - S(8), 10), titleH, TRUE);
    MoveWindow(g_btnLaunch, x3 + w3 - launchW, M, launchW, titleH, TRUE);

    int y0 = M + titleH + S(8);
    int yShotBtn = H - M - BH;
    int thumbsH = g_thH + S(36);
    int yThumbs = yShotBtn - BG - thumbsH;
    int total = (yThumbs - S(4)) - (y0 + HDR + S(6) + HDR);   // высота описания + превью
    int dh = IMax(total * 30 / 100, S(60));
    int ph = IMax(total - dh, S(80));
    MoveWindow(g_hdrDesc, x3, y0, w3, HDR, TRUE);
    MoveWindow(g_desc, x3, y0 + HDR, w3, dh, TRUE);
    int yShots = y0 + HDR + dh + S(6);
    MoveWindow(g_hdrShots, x3, yShots, w3, HDR, TRUE);
    MoveWindow(g_preview, x3, yShots + HDR, w3, ph, TRUE);
    MoveWindow(g_thumbs, x3, yThumbs, w3, thumbsH, TRUE);

    int bx = x3, bw1 = FS(180), bw2 = FS(160), bw3 = FS(150);
    MoveWindow(g_btnShotAdd, bx, yShotBtn, bw1, BH, TRUE);
    MoveWindow(g_btnShotPaste, bx + bw1 + BG, yShotBtn, bw2, BH, TRUE);
    MoveWindow(g_btnShotDelete, x3 + w3 - bw3, yShotBtn, bw3, BH, TRUE);
}

static BOOL CALLBACK SetFontEnumProc(HWND h, LPARAM) {
    SendMessageW(h, WM_SETFONT, (WPARAM)g_font, FALSE);
    return TRUE;
}

// применить новый шрифт / размер к уже созданному окну
static void ChangeFonts() {
    HFONT of = g_font, ob = g_fontBold, ot = g_fontTitle;
    BuildFonts();
    EnumChildWindows(g_hwnd, SetFontEnumProc, 0);
    HWND hdrs[] = { g_hdrCats, g_hdrGames, g_hdrDesc, g_hdrShots };
    for (HWND h : hdrs) SendMessageW(h, WM_SETFONT, (WPARAM)g_fontBold, FALSE);
    SendMessageW(g_title, WM_SETFONT, (WPARAM)g_fontTitle, FALSE);
    SendMessageW(g_catList, LB_SETITEMHEIGHT, 0, CatItemHeight());
    if (of) DeleteObject(of);
    if (ob) DeleteObject(ob);
    if (ot) DeleteObject(ot);
    Layout(g_hwnd);
    RedrawWindow(g_hwnd, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
}

static int GapAt(int x) {
    if (g_lockCols) return 0;                  // колонки закреплены
    const int M = S(8), G = S(8);
    int g1 = M + g_w1, g2 = M + g_w1 + G + g_w2;
    if (x >= g1 && x < g1 + G) return 1;
    if (x >= g2 && x < g2 + G) return 2;
    return 0;
}

static void ShowGamesContextMenu(LPARAM lp) {
    POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    int idx = -1;
    if (pt.x == -1 && pt.y == -1) {             // вызвано с клавиатуры
        idx = ListView_GetNextItem(g_gameList, -1, LVNI_SELECTED);
        if (idx >= 0) {
            RECT r;
            ListView_GetItemRect(g_gameList, idx, &r, LVIR_BOUNDS);
            pt.x = r.left + S(20);
            pt.y = r.bottom;
            ClientToScreen(g_gameList, &pt);
        } else {
            GetCursorPos(&pt);
        }
    } else {
        POINT c = pt;
        ScreenToClient(g_gameList, &c);
        LVHITTESTINFO hi = {};
        hi.pt = c;
        idx = ListView_HitTest(g_gameList, &hi);
        if (idx >= 0)
            ListView_SetItemState(g_gameList, idx, LVIS_SELECTED | LVIS_FOCUSED,
                                  LVIS_SELECTED | LVIS_FOCUSED);
    }

    HMENU menu = CreatePopupMenu();
    if (idx >= 0) {
        AppendMenuW(menu, MF_STRING, ID_MENU_LAUNCH, TR(L"▶ Запустить"));
        AppendMenuW(menu, MF_STRING, ID_MENU_EDIT, TR(L"Изменить…"));
        HMENU move = CreatePopupMenu();
        AppendMenuW(move, MF_STRING, ID_MENU_MOVE_BASE, TR(L"(без категории)"));
        for (size_t i = 0; i < g_cats.size(); ++i)
            AppendMenuW(move, MF_STRING, ID_MENU_MOVE_BASE + 1 + i, g_cats[i].c_str());
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)move, TR(L"Переместить в категорию"));
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_MENU_DELETE, TR(L"Удалить"));
    } else {
        AppendMenuW(menu, MF_STRING, ID_MENU_ADDGAME, TR(L"Добавить игру…"));
    }
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(menu);

    if (cmd == ID_MENU_LAUNCH) LaunchGame(g_curGameId);
    else if (cmd == ID_MENU_EDIT) EditGame();
    else if (cmd == ID_MENU_DELETE) DeleteGame();
    else if (cmd == ID_MENU_ADDGAME) AddGame();
    else if (cmd >= ID_MENU_MOVE_BASE && cmd < ID_MENU_MOVE_BASE + 1000) {
        int k = cmd - ID_MENU_MOVE_BASE;
        if (k == 0) MoveGame(L"");
        else if (k - 1 < (int)g_cats.size()) MoveGame(g_cats[k - 1]);
    }
}

// Полная отрисовка строки списка игр: цвет фона, текста и выделения берутся из темы.
static LRESULT OnGameListCustomDraw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        int i = (int)cd->nmcd.dwItemSpec;
        HDC dc = cd->nmcd.hdc;
        RECT rc = cd->nmcd.rc;
        bool sel = (ListView_GetItemState(g_gameList, i, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        bool missing = i >= 0 && i < (int)g_listMissing.size() && g_listMissing[i];

        HBRUSH br = CreateSolidBrush(sel ? g_th.sel : g_th.panel);
        FillRect(dc, &rc, br);
        DeleteObject(br);

        int iw = g_iconW, ih = g_iconH;
        LVITEMW it = {};
        it.mask = LVIF_IMAGE;
        it.iItem = i;
        ListView_GetItem(g_gameList, &it);
        if (it.iImage >= 0 && it.iImage < (int)g_iconHandles.size())
            DrawIconEx(dc, rc.left + S(4), rc.top + (rc.bottom - rc.top - ih) / 2, g_iconHandles[it.iImage], iw, ih,
                       0, nullptr, DI_NORMAL);                       // DI_NORMAL: значок с прозрачностью без чёрного фона

        wchar_t text[260] = {};
        ListView_GetItemText(g_gameList, i, 0, text, ARRAYSIZE(text));
        RECT tr = rc;
        tr.left += S(4) + iw + S(8);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, sel ? g_th.selText : (missing ? g_th.hint : g_th.text));
        DrawTextW(dc, text, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        return CDRF_SKIPDEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}

// Миниатюры скриншотов: рамка выделения рисуется цветом выделения темы.
static LRESULT OnThumbsCustomDraw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        int i = (int)cd->nmcd.dwItemSpec;
        HDC dc = cd->nmcd.hdc;
        RECT rc = cd->nmcd.rc;
        bool sel = (ListView_GetItemState(g_thumbs, i, LVIS_SELECTED) & LVIS_SELECTED) != 0;
        HBRUSH br = CreateSolidBrush(sel ? g_th.sel : g_th.panel);
        FillRect(dc, &rc, br);
        DeleteObject(br);
        HIMAGELIST il = ListView_GetImageList(g_thumbs, LVSIL_SMALL);
        if (il)
            ImageList_Draw(il, i, dc, rc.left + (rc.right - rc.left - g_thW) / 2,
                           rc.top + (rc.bottom - rc.top - g_thH) / 2, ILD_NORMAL);
        return CDRF_SKIPDEFAULT;
    }
    }
    return CDRF_DODEFAULT;
}

static void CreateControls(HWND hwnd) {
    BuildFonts();                                  // шрифт и размер из настроек

    g_thW = S(160);
    g_thH = S(90);
    g_pref1 = S(g_saved1);
    g_pref2 = S(g_saved2);
    g_w1 = g_pref1;
    g_w2 = g_pref2;

    const DWORD CE = 0;                            // рамки рисует WM_PAINT главного окна цветом темы
    auto header = [&](const wchar_t* text) {
        HWND h = Mk(hwnd, L"STATIC", text, SS_LEFT | SS_NOPREFIX, ID_HDR);
        SendMessageW(h, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
        return h;
    };

    // колонка 1
    g_hdrCats = header(TR(L"Категории"));
    g_catList = Mk(hwnd, L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS |
                   WS_VSCROLL | WS_TABSTOP, ID_CATLIST, CE);
    SendMessageW(g_catList, LB_SETITEMHEIGHT, 0, CatItemHeight());
    SetWindowSubclass(g_catList, CatListSubclass, 1, 0);        // перетаскивание категорий
    g_btnCatAdd = Mk(hwnd, L"BUTTON", TR(L"＋ Добавить категорию"), BS_OWNERDRAW | WS_TABSTOP, ID_CAT_ADD);
    g_btnCatRename = Mk(hwnd, L"BUTTON", TR(L"Переименовать"), BS_OWNERDRAW | WS_TABSTOP, ID_CAT_RENAME);
    g_btnCatDelete = Mk(hwnd, L"BUTTON", TR(L"Удалить"), BS_OWNERDRAW | WS_TABSTOP, ID_CAT_DELETE);
    g_btnSettings = Mk(hwnd, L"BUTTON", TR(L"\u2699  Настройки"), BS_OWNERDRAW | WS_TABSTOP, ID_SETTINGS);

    // колонка 2
    g_hdrGames = header(TR(L"Игры"));
    g_gameList = Mk(hwnd, WC_LISTVIEWW, L"",
                    LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER |
                    WS_TABSTOP, ID_GAMELIST, CE);
    ListView_SetExtendedListViewStyle(g_gameList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    LVCOLUMNW col = {};
    col.mask = LVCF_WIDTH;
    col.cx = 200;
    ListView_InsertColumn(g_gameList, 0, &col);
    {
        // пустой список задаёт только высоту строк под значок; сами значки рисуются вручную (см. OnGameListCustomDraw)
        g_iconW = GetSystemMetrics(SM_CXICON);
        g_iconH = GetSystemMetrics(SM_CYICON);
        if (g_iconW < 16) g_iconW = 32;
        if (g_iconH < 16) g_iconH = 32;
        HIMAGELIST sz = ImageList_Create(g_iconW, g_iconH, ILC_COLOR32, 1, 1);
        if (sz) ListView_SetImageList(g_gameList, sz, LVSIL_SMALL);
    }
    SetWindowSubclass(g_gameList, DropSubclass, ID_GAMELIST, 0);
    DragAcceptFiles(g_gameList, TRUE);

    g_hint = Mk(hwnd, L"STATIC", TR(L"Двойной клик — запуск игры. Ярлыки и .exe можно перетаскивать прямо в список."),
                SS_LEFT, ID_HINT);
    g_btnGameAdd = Mk(hwnd, L"BUTTON", TR(L"＋ Добавить игру"), BS_OWNERDRAW | WS_TABSTOP, ID_GAME_ADD);
    g_btnGameEdit = Mk(hwnd, L"BUTTON", TR(L"Изменить"), BS_OWNERDRAW | WS_TABSTOP, ID_GAME_EDIT);
    g_btnGameDelete = Mk(hwnd, L"BUTTON", TR(L"Удалить"), BS_OWNERDRAW | WS_TABSTOP, ID_GAME_DELETE);

    // колонка 3
    g_title = Mk(hwnd, L"STATIC", TR(L"Выберите игру"), SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, ID_HDR);
    SendMessageW(g_title, WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
    g_btnLaunch = Mk(hwnd, L"BUTTON", TR(L"▶  Запустить"), BS_OWNERDRAW | WS_TABSTOP, ID_LAUNCH);

    g_hdrDesc = header(TR(L"Описание"));
    g_desc = Mk(hwnd, L"EDIT", L"", ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
                ID_DESC, CE);
    SendMessageW(g_desc, EM_LIMITTEXT, 0, 0);

    g_hdrShots = header(TR(L"Скриншоты"));
    g_preview = Mk(hwnd, L"GLPreview", L"", 0, ID_PREVIEW, CE);
    DragAcceptFiles(g_preview, TRUE);

    g_thumbs = Mk(hwnd, WC_LISTVIEWW, L"",
                  LVS_LIST | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, ID_THUMBS, CE);
    ListView_SetExtendedListViewStyle(g_thumbs, LVS_EX_DOUBLEBUFFER);
    SetWindowSubclass(g_thumbs, DropSubclass, ID_THUMBS, 0);
    DragAcceptFiles(g_thumbs, TRUE);

    g_btnShotAdd = Mk(hwnd, L"BUTTON", TR(L"＋ Добавить скриншоты"), BS_OWNERDRAW | WS_TABSTOP, ID_SHOT_ADD);
    g_btnShotPaste = Mk(hwnd, L"BUTTON", TR(L"Вставить из буфера"), BS_OWNERDRAW | WS_TABSTOP, ID_SHOT_PASTE);
    g_btnShotDelete = Mk(hwnd, L"BUTTON", TR(L"Удалить скриншот"), BS_OWNERDRAW | WS_TABSTOP, ID_SHOT_DELETE);

    ApplyThemeAll();
}

static LRESULT CALLBACK MainProc(HWND hwnd, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        g_hwnd = hwnd;
        CreateControls(hwnd);
        RefreshCategories(L"");
        RegisterHotKey(hwnd, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');   // Ctrl+Alt+S
        InstallCaptureHook();                                                  // клавиша скриншота
        PadInit();                                                             // геймпады
        return 0;

    case WM_PAD_EVENT:
        PadHandleEvent(w, l);
        return 0;
    case WM_PAD_DEVICES:
        PadOnDevices(w, l);
        return 0;
    case WM_PAD_LEARNED:
        PadOnLearned(w, l);
        return 0;

    case WM_SIZE:
        if (g_catList && w != SIZE_MINIMIZED) Layout(hwnd);
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO* mi = (MINMAXINFO*)l;
        mi->ptMinTrackSize.x = S(1000);
        mi->ptMinTrackSize.y = S(600);
        return 0;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return OnCtlColor(m, (HDC)w, (HWND)l);

    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(hwnd, &rc);
        FillRect((HDC)w, &rc, g_brBg);
        return 1;
    }

    case WM_ACTIVATE:                                      // подсветка фокуса только у активного окна
        InvalidateRect(hwnd, nullptr, FALSE);
        break;

    case WM_PAINT: {                                       // рамки вокруг колонок и полей цветом из настроек
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        HWND frames[] = { g_catList, g_gameList, g_desc, g_preview, g_thumbs };
        for (HWND c : frames)
            if (c) FrameChild(hwnd, c, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT* mi = (MEASUREITEMSTRUCT*)l;
        if (mi->CtlType == ODT_LISTBOX) { mi->itemHeight = CatItemHeight(); return TRUE; }
        break;
    }

    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)l;
        if (d->CtlType == ODT_LISTBOX) { DrawCatItem(d); return TRUE; }
        if (d->CtlType == ODT_BUTTON) {
            COLORREF face = kNoColor;
            if (d->CtlID == ID_LAUNCH && !(d->itemState & ODS_DISABLED)) face = RGB(46, 125, 50);
            DrawThemedButton(d, face, false);
            return TRUE;
        }
        break;
    }

    case WM_COMMAND: {
        int id = LOWORD(w), code = HIWORD(w);
        if (code == LBN_SETFOCUS || code == LBN_KILLFOCUS || code == EN_SETFOCUS || code == EN_KILLFOCUS ||
            code == CBN_SETFOCUS || code == CBN_KILLFOCUS)
            InvalidateRect(hwnd, nullptr, FALSE);                              // рамка списка с фокусом
        switch (id) {
        case ID_CATLIST:
            if (code == LBN_SELCHANGE) OnCatSelChange();
            break;
        case ID_CAT_ADD:     AddCategory(); break;
        case ID_CAT_RENAME:  RenameCategory(); break;
        case ID_CAT_DELETE:  DeleteCategory(); break;
        case ID_GAME_ADD:    AddGame(); break;
        case ID_GAME_EDIT:   EditGame(); break;
        case ID_GAME_DELETE: DeleteGame(); break;
        case ID_LAUNCH:      LaunchGame(g_curGameId); break;
        case ID_DESC:
            if (code == EN_CHANGE && !g_loading && !g_curGameId.empty()) {
                g_descDirty = true;
                SetTimer(hwnd, kTimerDesc, 700, nullptr);
            }
            break;
        case ID_PREVIEW:
            if (code == STN_CLICKED) OpenViewer();
            break;
        case ID_SHOT_ADD:    AddShotsDialog(); break;
        case ID_SHOT_PASTE:  PasteShot(); break;
        case ID_SHOT_DELETE: RemoveShot(); break;
        case ID_SETTINGS:    SettingsDialog(); break;
        }
        return 0;
    }

    case WM_NOTIFY: {
        NMHDR* nh = (NMHDR*)l;
        if (nh->code == NM_SETFOCUS || nh->code == NM_KILLFOCUS) InvalidateRect(hwnd, nullptr, FALSE);
        if (nh->idFrom == ID_GAMELIST) {
            if (nh->code == LVN_ITEMCHANGED) {
                NMLISTVIEW* p = (NMLISTVIEW*)l;
                if (!g_rebuilding && (p->uChanged & LVIF_STATE) &&
                    (p->uNewState & LVIS_SELECTED) && !(p->uOldState & LVIS_SELECTED) &&
                    p->iItem >= 0 && p->iItem < (int)g_listIds.size()) {
                    if (g_listIds[p->iItem] != g_curGameId) ShowGame(g_listIds[p->iItem]);
                }
            } else if (nh->code == LVN_ITEMACTIVATE) {
                NMITEMACTIVATE* a = (NMITEMACTIVATE*)l;
                if (a->iItem >= 0 && a->iItem < (int)g_listIds.size()) LaunchGame(g_listIds[a->iItem]);
            } else if (nh->code == LVN_KEYDOWN) {
                if (((NMLVKEYDOWN*)l)->wVKey == VK_DELETE) DeleteGame();
            } else if (nh->code == NM_CUSTOMDRAW) {
                return OnGameListCustomDraw((NMLVCUSTOMDRAW*)l);
            }
        } else if (nh->idFrom == ID_THUMBS) {
            if (nh->code == LVN_ITEMCHANGED) {
                NMLISTVIEW* p = (NMLISTVIEW*)l;
                if (!g_rebuilding && (p->uChanged & LVIF_STATE) &&
                    (p->uNewState & LVIS_SELECTED) && !(p->uOldState & LVIS_SELECTED))
                    ShowPreview(p->iItem);
            } else if (nh->code == NM_DBLCLK) {
                OpenViewer();
            } else if (nh->code == LVN_KEYDOWN) {
                if (((NMLVKEYDOWN*)l)->wVKey == VK_DELETE) RemoveShot();
            } else if (nh->code == NM_CUSTOMDRAW) {
                return OnThumbsCustomDraw((NMLVCUSTOMDRAW*)l);
            }
        }
        return 0;
    }

    case WM_CONTEXTMENU:
        if ((HWND)w == g_gameList) { ShowGamesContextMenu(l); return 0; }
        break;

    case WM_HOTKEY:
        if (w == 1) ToggleShaderOnForeground();
        return 0;

    case WM_CAPTURE_KEY:
        DoCapture();
        return 0;

    case WM_OPEN_EDITOR:
        OpenShaderEditor((HWND)l);
        return 0;

    case WM_SHOT_READY:
        OnShotReady((ShotData*)l);
        return 0;

    case WM_OVERLAY_ERROR: {
        std::wstring* msg = (std::wstring*)l;
        if (msg) { Warn(*msg); delete msg; }
        return 0;
    }

    case WM_TIMER:
        if (w == kTimerDesc) FlushDesc();
        else if (w == kTimerPad) PadOnTimer();
        else if (w == kTimerEdReturn) {
            KillTimer(hwnd, kTimerEdReturn);
            HWND gw = g_edReturnWnd;
            g_edReturnWnd = nullptr;
            if (gw && IsWindow(gw) && !g_edWnd.load()) {
                if (IsIconic(gw)) ShowWindowAsync(gw, SW_RESTORE);
                ForceForeground(gw);
            }
        }
        return 0;

    // --- перетаскиваемые разделители между колонками ---
    case WM_SETCURSOR: {
        if ((HWND)w == hwnd && LOWORD(l) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd, &p);
            if (g_drag || GapAt(p.x)) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(l);
        int gap = GapAt(x);
        if (gap) {
            g_drag = gap;
            const int M = S(8), G = S(8);
            int gapStart = (gap == 1) ? (M + g_w1) : (M + g_w1 + G + g_w2);
            g_dragOff = x - gapStart;
            SetCapture(hwnd);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_drag) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            int x = GET_X_LPARAM(l);
            const int M = S(8), G = S(8), min1 = S(150), min2 = S(220), minR = S(380);
            if (g_drag == 1) {
                int maxW = rc.right - 2 * M - 2 * G - g_w2 - minR;
                g_w1 = IMax(min1, IMin(x - M - g_dragOff, maxW));
            } else {
                int maxW = rc.right - 2 * M - 2 * G - g_w1 - minR;
                g_w2 = IMax(min2, IMin(x - g_dragOff - (M + g_w1 + G), maxW));
            }
            g_pref1 = g_w1;
            g_pref2 = g_w2;
            Layout(hwnd);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_drag) { g_drag = 0; ReleaseCapture(); SettingsSave(); }
        return 0;

    case WM_CLOSE:
        FlushDesc();
        SettingsSave();
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        PadShutdown();
        UnregisterHotKey(hwnd, 1);
        RemoveCaptureHook();
        g_quitting = true;
        StopOverlay();
        HookShutdownAll();
        g_previewBmp.reset();                 // освободить GDI+ объекты до GdiplusShutdown
        for (HICON hi : g_iconHandles) if (hi) DestroyIcon(hi);
        g_iconHandles.clear();
        g_iconCache.clear();
        Log(L"Выход из лаунчера");
        DeleteObject(g_font);
        DeleteObject(g_fontBold);
        DeleteObject(g_fontTitle);
        DeleteObject(g_brBg);
        DeleteObject(g_brPanel);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, m, w, l);
}

// ----------------------------------------------------------------------------
//  Точка входа
// ----------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInstance;
    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HDC sdc = GetDC(nullptr);
    g_dpi = GetDeviceCaps(sdc, LOGPIXELSX);
    ReleaseDC(nullptr, sdc);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_BAR_CLASSES };
    InitCommonControlsEx(&icc);

    Gdiplus::GdiplusStartupInput gsi;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gsi, nullptr);

    // папка с данными рядом с .exe
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    std::wstring exeDir = FileDir(exe);
    g_dataDir = exeDir + L"\\launcher_data";
    g_shotsDir = g_dataDir + L"\\screenshots";
    g_dataFile = g_dataDir + L"\\library.dat";
    g_settingsFile = g_dataDir + L"\\settings.dat";            // старый формат (для переноса)
    g_settingsIni = g_dataDir + L"\\settings.ini";
    g_catsDir = g_dataDir + L"\\categories";
    SHCreateDirectoryExW(nullptr, g_shotsDir.c_str(), nullptr);
    LogInit();
    SetUnhandledExceptionFilter(CrashFilter);
    Log(L"==== Запуск Game Launcher ====");
    Log(L"exe: %ls", exe);
    Log(L"DPI %d, поддержка шейдеров в сборке: %ls", g_dpi, HAVE_LIBRASHADER ? L"да" : L"нет");
    LibLoad();
    SettingsLoad();
    RecomputeTheme();

    // регистрация классов окон
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hIconSm = LoadIcon(nullptr, IDI_APPLICATION);

    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpfnWndProc = MainProc;
    wc.lpszClassName = L"GLMain";
    RegisterClassExW(&wc);

    wc.lpfnWndProc = DlgProc;
    wc.lpszClassName = L"GLDialog";
    RegisterClassExW(&wc);

    wc.hbrBackground = nullptr;
    wc.lpfnWndProc = PreviewProc;
    wc.lpszClassName = L"GLPreview";
    RegisterClassExW(&wc);

    wc.hbrBackground = nullptr;
    wc.lpfnWndProc = ViewerProc;
    wc.lpszClassName = L"GLViewer";
    RegisterClassExW(&wc);

    wc.hbrBackground = nullptr;
    wc.lpfnWndProc = EditorProc;
    wc.lpszClassName = L"GLShaderEditor";
    RegisterClassExW(&wc);

    wc.hbrBackground = nullptr;
    wc.lpfnWndProc = PadPageProc;
    wc.lpszClassName = L"GLPadPage";
    RegisterClassExW(&wc);

#if HAVE_LIBRASHADER
    wc.lpfnWndProc = OverlayWndProc;
    wc.lpszClassName = L"GLShaderOverlay";
    RegisterClassExW(&wc);
#endif

    HWND hwnd = CreateWindowExW(0, L"GLMain", kAppTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                CW_USEDEFAULT, CW_USEDEFAULT, S(1280), S(760),
                                nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) return 1;
    if (g_hasPlacement) {                      // восстановить положение и размер окна
        WINDOWPLACEMENT wp = {};
        wp.length = sizeof(wp);
        wp.rcNormalPosition = g_placement;
        wp.showCmd = g_wasMax ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        SetWindowPlacement(hwnd, &wp);
    } else {
        ShowWindow(hwnd, nCmdShow);
    }
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (EditorHandleKeyMsg(msg)) continue;                 // клавиши в окне редактора шейдеров
        {   // страница «Настройки геймпада»: Tab, стрелки, Esc с клавиатуры
            HWND pg = g_padPage.load();
            if (pg && msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST &&
                (msg.hwnd == pg || IsChild(pg, msg.hwnd)) && IsDialogMessageW(pg, &msg))
                continue;
        }
        // Tab-навигация между элементами главного окна
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB && IsDialogMessageW(hwnd, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Gdiplus::GdiplusShutdown(gdiToken);
    CoUninitialize();
    return (int)msg.wParam;
}
