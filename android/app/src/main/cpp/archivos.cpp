#include "archivos.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>

// El principio es igual que en libretro-common: para algunos archivos el núcleo mira `fp` por su cuenta.
struct retro_vfs_file_handle {
    int64_t size = 0;
    uint64_t mappos = 0, mapsize = 0;
    FILE* fp = nullptr;
    // Lo propio
    int fd = -1;            // solo el juego: cada vez que se abre lleva su propia posición
    int64_t pos = 0;
    std::string path;
};

namespace {

using File = retro_vfs_file_handle;
std::string game_path;
int game_fd = -1;
bool strict = false;
std::atomic<bool> failed{false};
std::atomic<float> progress{0};

const char* get_path(File* f) { return f->path.c_str(); }

File* open_file(const char* path, unsigned mode, unsigned) {
    auto* f = new File;
    f->path = path;
    if (game_fd >= 0 && game_path == path) {
        struct stat st{};
        if (mode != RETRO_VFS_FILE_ACCESS_READ || fstat(game_fd, &st) != 0) { delete f; return nullptr; }
        f->fd = game_fd;
        f->size = st.st_size;
        return f;
    }
    const char* how = nullptr;
    switch (mode) {
    case RETRO_VFS_FILE_ACCESS_READ: how = "rb"; break;
    case RETRO_VFS_FILE_ACCESS_WRITE: how = "wb"; break;
    case RETRO_VFS_FILE_ACCESS_READ_WRITE: how = "w+b"; break;
    case RETRO_VFS_FILE_ACCESS_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING:
    case RETRO_VFS_FILE_ACCESS_READ_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING: how = "r+b"; break;
    }
    struct stat st{};
    if (!how || (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) || !(f->fp = fopen(path, how))) { delete f; return nullptr; }
    return f;
}

int close_file(File* f) {
    int r = f->fp ? fclose(f->fp) : 0;
    delete f;
    return r == 0 ? 0 : -1;
}

int64_t file_size(File* f) {
    if (!f->fp) return f->size;
    fflush(f->fp);
    struct stat st{};
    return fstat(fileno(f->fp), &st) == 0 ? int64_t(st.st_size) : -1;
}

int64_t tell(File* f) { return f->fp ? int64_t(ftello(f->fp)) : f->pos; }

int64_t seek(File* f, int64_t offset, int from) {
    if (f->fp) {
        int whence = from == RETRO_VFS_SEEK_POSITION_START ? SEEK_SET : from == RETRO_VFS_SEEK_POSITION_CURRENT ? SEEK_CUR : SEEK_END;
        return fseeko(f->fp, off_t(offset), whence) == 0 ? 0 : -1;
    }
    int64_t to = offset + (from == RETRO_VFS_SEEK_POSITION_START ? 0 : from == RETRO_VFS_SEEK_POSITION_CURRENT ? f->pos : f->size);
    if (to < 0) return -1;
    f->pos = to;
    return 0;
}

int64_t read_file(File* f, void* out, uint64_t len) {
    if (f->fp) {
        size_t n = fread(out, 1, size_t(len), f->fp);
        return n == 0 && ferror(f->fp) ? -1 : int64_t(n);
    }
    uint64_t done = 0;
    while (done < len) {
        ssize_t n = pread(f->fd, static_cast<char*>(out) + done, size_t(std::min<uint64_t>(len - done, 1 << 30)), off_t(f->pos));
        if (n <= 0 && strict && f->pos < f->size) {
            failed = true;
            n = ssize_t(std::min<uint64_t>(len - done, uint64_t(f->size - f->pos)));
            std::memset(static_cast<char*>(out) + done, 0, size_t(n));
        }
        if (n < 0) return done ? int64_t(done) : -1;
        if (n == 0) break;
        done += uint64_t(n);
        f->pos += n;
    }
    if (f->size > 0) progress = float(double(f->pos) / double(f->size));
    return int64_t(done);
}

int64_t write_file(File* f, const void* data, uint64_t len) { return f->fp ? int64_t(fwrite(data, 1, size_t(len), f->fp)) : -1; }
int flush(File* f) { return f->fp && fflush(f->fp) != 0 ? -1 : 0; }
int remove_file(const char* path) { return remove(path) == 0 ? 0 : -1; }
int rename_file(const char* from, const char* to) { return rename(from, to) == 0 ? 0 : -1; }
int64_t truncate_file(File* f, int64_t size) { return f->fp && fflush(f->fp) == 0 && ftruncate(fileno(f->fp), off_t(size)) == 0 ? 0 : -1; }

retro_vfs_interface files = {get_path, open_file, close_file, file_size, tell, seek, read_file, write_file, flush, remove_file, rename_file, truncate_file};

} // namespace

retro_vfs_interface* files_interface() { return &files; }
void files_set_strict(bool on) { strict = on; failed = false; progress = 0; }
float files_progress() { return progress; }
bool files_failed() { return failed; }
void files_set_game(const char* path, int fd) { game_path = path; game_fd = fd; }
