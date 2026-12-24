// Implementación de melonDS::Platform para el núcleo libretro: lo que melonDS pide al
// programa que lo usa (archivos, hilos, guardado, red, cámara, micrófono...).
//
// Basado en la interfaz de src/Platform.h de melonDS (GPLv3).

#include "Platform.h"
#include "SPI_Firmware.h"
#include "melonds_state.h"
#include "internet.h"
#include "local_mp.h"

#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#elif defined(__ANDROID__)
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;

uint64_t melon_now_ms() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return duration_cast<milliseconds>(steady_clock::now() - start).count();
}

static void flush_one(const std::string& save_dir, const std::string& save_path, const std::vector<uint8_t>& data,
                      bool& dirty, uint64_t changed_ms, bool force);

void melon_flush_save(bool force) {
    std::lock_guard<std::mutex> lock(g_melon.save_lock);
    flush_one(g_melon.save_dir, g_melon.save_path, g_melon.save_data, g_melon.save_dirty, g_melon.save_changed_ms, force);
    if (!g_melon.gba_save_path.empty())
        flush_one(fs::u8path(g_melon.gba_save_path).parent_path().u8string(), g_melon.gba_save_path, g_melon.gba_save_data,
                  g_melon.gba_save_dirty, g_melon.gba_save_changed_ms, force);
}

static void flush_one(const std::string& save_dir, const std::string& save_path, const std::vector<uint8_t>& data,
                      bool& dirty, uint64_t changed_ms, bool force) {
    if (!dirty || save_path.empty()) return;
    if (!force && melon_now_ms() - changed_ms < 1000) return; // esperar a que termine de escribir

    std::error_code ec;
    fs::create_directories(fs::u8path(save_dir), ec);
    std::string tmp = save_path + ".tmp";
    FILE* f = nullptr;
#ifdef _WIN32
    f = _wfopen(fs::u8path(tmp).wstring().c_str(), L"wb");
#else
    f = std::fopen(tmp.c_str(), "wb");
#endif
    if (!f) return;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = (std::fclose(f) == 0) && ok;
    if (ok) {
        // Escribir en un temporal y renombrar: así nunca queda un .sav a medias.
        fs::rename(fs::u8path(tmp), fs::u8path(save_path), ec);
        if (!ec) {
            dirty = false;
            if (g_melon.log) g_melon.log(RETRO_LOG_INFO, "[melonDS] Partida guardada en %s\n", save_path.c_str());
        }
    }
}

namespace melonDS::Platform {

// ------------------------------------------------------------------ Parada
void SignalStop(StopReason reason, void*) {
    g_melon.stopped = true;
    if (g_melon.log) g_melon.log(RETRO_LOG_WARN, "[melonDS] emulación detenida (motivo %d)\n", int(reason));
}

// ------------------------------------------------------------------ Archivos
static FILE* open_utf8(const std::string& path, const char* mode) {
#ifdef _WIN32
    std::wstring wmode(mode, mode + std::strlen(mode));
    return _wfopen(fs::u8path(path).wstring().c_str(), wmode.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

static FILE* fh(FileHandle* f) { return reinterpret_cast<FILE*>(f); }

std::string GetLocalFilePath(const std::string& filename) {
    fs::path p = fs::u8path(filename);
    if (p.is_absolute()) return filename;
    return (fs::u8path(g_melon.system_dir) / p).u8string();
}

FileHandle* OpenFile(const std::string& path, FileMode mode) {
    if ((mode & (FileMode::ReadWrite | FileMode::Append)) == FileMode::None) return nullptr;

    std::error_code ec;
    bool exists = fs::exists(fs::u8path(path), ec);
    bool read = mode & FileMode::Read, write = mode & FileMode::Write;

    std::string m;
    if (mode & FileMode::Append) {
        m = read ? "a+" : "a";
    } else if (write) {
        if (!exists && (mode & FileMode::NoCreate)) return nullptr;
        if (exists && (mode & (FileMode::Preserve | FileMode::NoCreate))) m = "r+";
        else m = read ? "w+" : "w";
    } else {
        m = "r";
    }
    if (!(mode & FileMode::Text)) m += 'b';

    return reinterpret_cast<FileHandle*>(open_utf8(path, m.c_str()));
}

FileHandle* OpenLocalFile(const std::string& path, FileMode mode) {
    return OpenFile(GetLocalFilePath(path), mode);
}

bool FileExists(const std::string& name) {
    std::error_code ec;
    return fs::is_regular_file(fs::u8path(name), ec);
}

bool LocalFileExists(const std::string& name) { return FileExists(GetLocalFilePath(name)); }

bool CheckFileWritable(const std::string& filepath) {
    FILE* f = open_utf8(filepath, "ab");
    if (!f) return false;
    std::fclose(f);
    return true;
}

bool CheckLocalFileWritable(const std::string& filepath) {
    return CheckFileWritable(GetLocalFilePath(filepath));
}

bool CloseFile(FileHandle* file) { return std::fclose(fh(file)) == 0; }
bool IsEndOfFile(FileHandle* file) { return std::feof(fh(file)) != 0; }
bool FileReadLine(char* str, int count, FileHandle* file) { return std::fgets(str, count, fh(file)) != nullptr; }

u64 FilePosition(FileHandle* file) {
#ifdef _WIN32
    return static_cast<u64>(_ftelli64(fh(file)));
#else
    return static_cast<u64>(ftello(fh(file)));
#endif
}

bool FileSeek(FileHandle* file, s64 offset, FileSeekOrigin origin) {
    int whence = origin == FileSeekOrigin::Start ? SEEK_SET
               : origin == FileSeekOrigin::Current ? SEEK_CUR : SEEK_END;
#ifdef _WIN32
    return _fseeki64(fh(file), offset, whence) == 0;
#else
    return fseeko(fh(file), offset, whence) == 0;
#endif
}

void FileRewind(FileHandle* file) { std::rewind(fh(file)); }
u64 FileRead(void* data, u64 size, u64 count, FileHandle* file) { return std::fread(data, size, count, fh(file)); }
bool FileFlush(FileHandle* file) { return std::fflush(fh(file)) == 0; }
u64 FileWrite(const void* data, u64 size, u64 count, FileHandle* file) { return std::fwrite(data, size, count, fh(file)); }

u64 FileWriteFormatted(FileHandle* file, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = std::vfprintf(fh(file), fmt, args);
    va_end(args);
    return n < 0 ? 0 : static_cast<u64>(n);
}

u64 FileLength(FileHandle* file) {
    u64 pos = FilePosition(file);
    FileSeek(file, 0, FileSeekOrigin::End);
    u64 len = FilePosition(file);
    FileSeek(file, static_cast<s64>(pos), FileSeekOrigin::Start);
    return len;
}

// ------------------------------------------------------------------ Registro
void Log(LogLevel level, const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (g_melon.log) {
        retro_log_level l = level == Debug ? RETRO_LOG_DEBUG
                          : level == Info  ? RETRO_LOG_INFO
                          : level == Warn  ? RETRO_LOG_WARN : RETRO_LOG_ERROR;
        g_melon.log(l, "[melonDS] %s", buf);
    } else {
        std::fputs(buf, stderr);
    }
}

// ------------------------------------------------------------------ Hilos y sincronización
struct Thread { std::thread t; };

Thread* Thread_Create(std::function<void()> func) { return new Thread{std::thread(std::move(func))}; }
void Thread_Wait(Thread* thread) { if (thread->t.joinable()) thread->t.join(); }
void Thread_Free(Thread* thread) {
    if (thread->t.joinable()) thread->t.join();
    delete thread;
}

struct Semaphore {
    std::mutex m;
    std::condition_variable cv;
    int count = 0;
};

Semaphore* Semaphore_Create() { return new Semaphore(); }
void Semaphore_Free(Semaphore* sema) { delete sema; }
void Semaphore_Reset(Semaphore* sema) {
    std::lock_guard<std::mutex> lock(sema->m);
    sema->count = 0;
}
void Semaphore_Wait(Semaphore* sema) {
    std::unique_lock<std::mutex> lock(sema->m);
    sema->cv.wait(lock, [&] { return sema->count > 0; });
    --sema->count;
}
bool Semaphore_TryWait(Semaphore* sema, int timeout_ms) {
    std::unique_lock<std::mutex> lock(sema->m);
    if (!sema->cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&] { return sema->count > 0; }))
        return false;
    --sema->count;
    return true;
}
void Semaphore_Post(Semaphore* sema, int count) {
    {
        std::lock_guard<std::mutex> lock(sema->m);
        sema->count += count;
    }
    if (count == 1) sema->cv.notify_one();
    else sema->cv.notify_all();
}

struct Mutex { std::mutex m; };
Mutex* Mutex_Create() { return new Mutex(); }
void Mutex_Free(Mutex* mutex) { delete mutex; }
void Mutex_Lock(Mutex* mutex) { mutex->m.lock(); }
void Mutex_Unlock(Mutex* mutex) { mutex->m.unlock(); }
bool Mutex_TryLock(Mutex* mutex) { return mutex->m.try_lock(); }

void Sleep(u64 usecs) { std::this_thread::sleep_for(std::chrono::microseconds(usecs)); }

u64 GetMSCount() { return melon_now_ms(); }
u64 GetUSCount() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return duration_cast<microseconds>(steady_clock::now() - start).count();
}

// ------------------------------------------------------------------ Guardado
void WriteNDSSave(const u8* savedata, u32 savelen, u32 writeoffset, u32 writelen, void*) {
    std::lock_guard<std::mutex> lock(g_melon.save_lock);
    if (g_melon.save_data.size() != savelen) g_melon.save_data.assign(savedata, savedata + savelen);
    else std::memcpy(g_melon.save_data.data() + writeoffset, savedata + writeoffset, writelen);
    g_melon.save_dirty = true;
    g_melon.save_changed_ms = melon_now_ms();
}

void WriteGBASave(const u8* savedata, u32 savelen, u32 writeoffset, u32 writelen, void*) {
    std::lock_guard<std::mutex> lock(g_melon.save_lock);
    if (g_melon.gba_save_data.size() != savelen) g_melon.gba_save_data.assign(savedata, savedata + savelen);
    else std::memcpy(g_melon.gba_save_data.data() + writeoffset, savedata + writeoffset, writelen);
    g_melon.gba_save_dirty = true;
    g_melon.gba_save_changed_ms = melon_now_ms();
}
void WriteFirmware(const Firmware& firmware, u32, u32, void*) { melon_save_wifi(firmware); } // firmware.bin nunca se toca
void WriteDateTime(int, int, int, int, int, int, void*) {}       // usamos siempre la hora del PC

// ------------------------------------------------------------------ Multijugador local (entre ventanas: local_mp.cpp)
void MP_Begin(void*) { LocalMP::begin(); }
void MP_End(void*) { LocalMP::end(); }
int MP_SendPacket(u8* data, int len, u64 ts, void*) { return LocalMP::send_packet(data, len, ts); }
int MP_RecvPacket(u8* data, u64* ts, void*) { return LocalMP::recv_packet(data, ts); }
int MP_SendCmd(u8* data, int len, u64 ts, void*) { return LocalMP::send_cmd(data, len, ts); }
int MP_SendReply(u8* data, int len, u64 ts, u16 aid, void*) { return LocalMP::send_reply(data, len, ts, aid); }
int MP_SendAck(u8* data, int len, u64 ts, void*) { return LocalMP::send_ack(data, len, ts); }
int MP_RecvHostPacket(u8* data, u64* ts, void*) { return LocalMP::recv_host_packet(data, ts); }
u16 MP_RecvReplies(u8* data, u64 ts, u16 aidmask, void*) { return LocalMP::recv_replies(data, ts, aidmask); }
// Internet por wifi (Nintendo WFC): internet.cpp. Apagado, no sale nada.
int Net_SendPacket(u8* data, int len, void*) { return Internet::send(data, len); }
int Net_RecvPacket(u8* data, void*) { return Internet::receive(data); }

// ------------------------------------------------------------------ Cámara y micrófono (silencio / negro)
void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32* frame, int width, int height, bool yuv, void*) {
    std::memset(frame, 0, size_t(yuv ? width / 2 : width) * height * sizeof(u32));
}
// Micrófono: el del programa (48 kHz, lo que pide melonDS). Solo se enciende cuando el juego escucha.
void Mic_Start(void*) {
    if (g_melon.mic) g_melon.mic_iface.set_mic_state(g_melon.mic, true);
}
void Mic_Stop(void*) {
    if (g_melon.mic) g_melon.mic_iface.set_mic_state(g_melon.mic, false);
}
int Mic_ReadInput(s16* data, int maxlength, void*) {
    if (!g_melon.mic || maxlength <= 0) return 0;
    int n = g_melon.mic_iface.read_mic(g_melon.mic, data, size_t(maxlength));
    return n > 0 ? n : 0;
}

// ------------------------------------------------------------------ AAC (solo DSi): no soportado
AACDecoder* AAC_Init() { return nullptr; }
void AAC_DeInit(AACDecoder*) {}
bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }

// ------------------------------------------------------------------ Accesorios
bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32, void*) { if (g_melon.rumble) g_melon.rumble(0, RETRO_RUMBLE_STRONG, 0xFFFF); }
void Addon_RumbleStop(void*) { if (g_melon.rumble) g_melon.rumble(0, RETRO_RUMBLE_STRONG, 0); }
float Addon_MotionQuery(MotionQueryType type, void*) {
    return type == MotionAccelerationZ ? 9.80665f : 0.0f; // consola quieta y en horizontal
}

// ------------------------------------------------------------------ Librerías dinámicas
DynamicLibrary* DynamicLibrary_Load(const char* lib) {
#ifdef _WIN32
    return reinterpret_cast<DynamicLibrary*>(LoadLibraryA(lib));
#elif defined(__ANDROID__) // el JIT pide así la memoria compartida
    return reinterpret_cast<DynamicLibrary*>(dlopen(lib, RTLD_NOW));
#else
    (void)lib;
    return nullptr;
#endif
}
void DynamicLibrary_Unload(DynamicLibrary* lib) {
#ifdef _WIN32
    if (lib) FreeLibrary(reinterpret_cast<HMODULE>(lib));
#elif defined(__ANDROID__)
    if (lib) dlclose(lib);
#else
    (void)lib;
#endif
}
void* DynamicLibrary_LoadFunction(DynamicLibrary* lib, const char* name) {
#ifdef _WIN32
    return lib ? reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(lib), name)) : nullptr;
#elif defined(__ANDROID__)
    return lib ? dlsym(lib, name) : nullptr;
#else
    (void)lib; (void)name;
    return nullptr;
#endif
}

} // namespace melonDS::Platform
