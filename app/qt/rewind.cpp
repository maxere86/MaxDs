#include "rewind.h"

#include <cstring>

Rewind::Rewind() : thread_([this] { worker(); }) {}

Rewind::~Rewind() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void Rewind::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    states_.clear();
    used_ = 0;
    has_pending_ = false;
    pending_.clear();
    ++generation_;
}

void Rewind::push(std::vector<unsigned char>&& state) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Si el hilo aún no terminó con el anterior, se sustituye: mejor saltar uno que frenar.
        pending_ = std::move(state);
        has_pending_ = true;
    }
    wake_.notify_one();
}

std::vector<unsigned char> Rewind::recycled() {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::move(spare_);
}

bool Rewind::pop(std::vector<unsigned char>& state) {
    QByteArray packed;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (has_pending_) { // el más nuevo todavía sin comprimir
            state = std::move(pending_);
            pending_.clear();
            has_pending_ = false;
            return true;
        }
        if (states_.empty()) return false;
        packed = std::move(states_.back());
        states_.pop_back();
        used_ -= size_t(packed.size());
    }
    QByteArray raw = qUncompress(packed);
    if (raw.isEmpty()) return false;
    state.assign(raw.begin(), raw.end());
    return true;
}

size_t Rewind::count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return states_.size() + (has_pending_ ? 1 : 0);
}

size_t Rewind::memory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return used_;
}

void Rewind::worker() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        wake_.wait(lock, [this] { return quit_ || has_pending_; });
        if (quit_) return;
        std::vector<unsigned char> raw = std::move(pending_);
        pending_.clear();
        has_pending_ = false;
        unsigned gen = generation_;
        lock.unlock();

        // Nivel 1: rápido; los estados tienen mucha memoria a cero y se comprimen muy bien.
        QByteArray packed = qCompress(raw.data(), qsizetype(raw.size()), 1);

        lock.lock();
        if (spare_.capacity() < raw.capacity()) spare_ = std::move(raw);
        if (gen != generation_ || packed.isEmpty()) continue; // se borró todo mientras tanto
        used_ += size_t(packed.size());
        states_.push_back(std::move(packed));
        while (used_ > budget_ && states_.size() > 1) {
            used_ -= size_t(states_.front().size());
            states_.pop_front();
        }
    }
}
