// ============================================================================
//  HookShared.h - общий блок памяти между GameLauncher.exe и GameHook64/32.dll
//
//  Лаунчер создаёт именованное отображение файла  Local\GLHookCtl_<pid игры>
//  ДО внедрения DLL в процесс игры. Хук открывает его, читает команды
//  (включить шейдер, пресет, снимок экрана) и пишет состояние обратно.
//  Файл подключается и к лаунчеру, и к DLL; кладите его рядом с обоими .cpp.
// ============================================================================
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#define GLH_MAGIC   0x31484C47u        // 'GLH1'
#define GLH_VERSION 3

// состояние хука (поле state)
enum {
    GLH_ST_NONE = 0,         // DLL ещё не запущена
    GLH_ST_LOADED = 1,       // DLL внутри игры, ждёт DXGI
    GLH_ST_HOOKED = 2,       // перехват Present установлен
    GLH_ST_ACTIVE = 3,       // шейдер применяется к кадрам игры
    GLH_ST_FAILED = 4,       // не получилось (см. status), лаунчер переключится на старый способ
    GLH_ST_UNSUPPORTED = 5   // игра использует не Direct3D 11 (см. status)
};

// какой графический API обрабатывает хук (поле api)
enum {
    GLH_API_NONE = 0,
    GLH_API_D3D11 = 1,
    GLH_API_D3D9 = 2,
    GLH_API_D3D12 = 3,       // зарезервировано (следующий этап)
    GLH_API_OPENGL = 4,      // зарезервировано
    GLH_API_VULKAN = 5       // зарезервировано
};

#pragma pack(push, 8)
struct GlhControl {
    DWORD magic;
    DWORD version;
    DWORD launcherPid;

    // ---- команды из лаунчера ----
    volatile LONG enabled;        // 1 = применять шейдер
    volatile LONG cfgGen;         // увеличивается при смене пресета / источника
    volatile LONG srcMode;        // номер в kShaderSrcNames (0 = авто)
    volatile LONG capReq;         // 0 нет, 1 исходный кадр, 2 кадр после шейдера
    volatile LONG capSeq;         // номер запроса снимка
    volatile LONG shutdown;       // 1 = остановить обработку (перехват остаётся, но кадры не трогает)
    wchar_t preset[520];          // полный путь к .slangp
    wchar_t dataDir[520];         // launcher_data
    wchar_t exeDir[520];          // папка GameLauncher.exe

    // ---- состояние от хука ----
    volatile LONG state;          // GLH_ST_*
    volatile LONG is64;           // 1 = 64-битная DLL
    volatile LONG heartbeat;      // GetTickCount() последнего Present или тика потока
    volatile LONG presents;       // сколько кадров DXGI видел хук
    volatile LONG frames;         // сколько кадров обработано шейдером
    volatile LONG shaderOk;       // 1 = цепочка шейдеров собрана и кадры идут
    volatile LONG fullscreen;     // 1 = swapchain игры в эксклюзивном полноэкранном режиме
    volatile LONG bbW, bbH;       // размер кадра игры
    volatile LONG api;            // GLH_API_*: через какой API идут кадры игры
    volatile LONG busy;           // 1 = хук сейчас компилирует шейдеры (кадр может "висеть" несколько секунд)
    volatile LONG errSeq;         // увеличивается при каждом новом сообщении об ошибке (текст в status)
    volatile LONG capDone;        // номер выполненного снимка (== capSeq, когда готов)
    volatile LONG capOk;          // 1 = снимок получился
    volatile LONG capW, capH;
    wchar_t status[320];          // последнее сообщение / причина отказа
    wchar_t capMap[96];           // имя отображения файла с пикселями снимка (BGRA)
};
#pragma pack(pop)

static inline void GlhCtlName(wchar_t* out, size_t n, DWORD pid) {
    wsprintfW(out, L"Local\\GLHookCtl_%lu", (unsigned long)pid);
    (void)n;
}
