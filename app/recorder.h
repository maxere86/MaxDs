// Grabación de vídeo MP4 (H.264 + AAC) con Media Foundation, que viene con Windows:
// no hace falta instalar nada. La codificación va en un hilo aparte para no frenar el juego.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class Recorder {
public:
    ~Recorder();

    // `width` y `height` deben ser pares. `audio_rate` = frecuencia del sonido del núcleo.
    bool start(const std::string& path_utf8, int width, int height, double fps, double audio_rate, std::string& error);
    void stop();                     // termina de escribir el archivo (espera al hilo)
    bool active() const { return running_; }
    int width() const { return width_; }
    int height() const { return height_; }

    // Un fotograma RGBA de arriba abajo, del tamaño de start(). Si el codificador va muy atrasado
    // se descarta (el vídeo sigue sincronizado con el sonido).
    void push_video(std::vector<uint8_t>&& rgba);
    // Avisa de que el núcleo ha emulado un fotograma (marca el tiempo del vídeo, también con avance rápido).
    void count_frame() { if (running_) ++core_frames_; }
    // Sonido estéreo intercalado a la frecuencia del núcleo.
    void push_audio(const int16_t* stereo, size_t frames);

private:
    struct Job { bool video; std::vector<uint8_t> data; int64_t time; };
    void worker();

    bool running_ = false;
    std::string path_;
    int width_ = 0, height_ = 0;
    double fps_ = 60.0, audio_rate_ = 48000.0;
    int64_t core_frames_ = 0;        // fotogramas emulados desde que empezó
    int64_t last_pushed_ = -1;       // el último que se mandó al codificador
    int64_t audio_out_frames_ = 0;   // muestras a 48 kHz ya preparadas
    double resample_pos_ = 0.0;      // posición del remuestreo lineal
    int16_t last_l_ = 0, last_r_ = 0;

    std::thread thread_;
    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    bool stopping_ = false;
    bool start_ok_ = false, started_ = false;
    std::string start_error_;
    std::condition_variable started_cv_;
};
