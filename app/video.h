// Dibujo con OpenGL: recibe los fotogramas del núcleo y los pinta en la ventana.
// La ventana y el contexto OpenGL los crea la interfaz (Qt); aquí solo se dibuja.
//
// Dos modos:
//  - Software: el núcleo nos da píxeles en memoria (melonDS).
//  - GPU ("hardware render"): el núcleo dibuja con OpenGL en un framebuffer nuestro (Azahar).
#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "libretro.h"

struct ViewRect { int x = 0, y = 0, w = 0, h = 0; };

class Video {
public:
    using ProcLoader = void* (*)(const char* name);

    // Con el contexto OpenGL ya activo.
    bool init(ProcLoader loader, std::string& error);
    void shutdown();

    // El núcleo informó (o cambió) su resolución y relación de aspecto.
    void set_geometry(const retro_game_geometry& geometry);
    const retro_game_geometry& geometry() const { return geometry_; }

    // ---- Modo software
    void upload_frame(const void* data, unsigned width, unsigned height, size_t pitch,
                      retro_pixel_format format);

    // ---- Modo GPU
    bool create_hw_framebuffer(unsigned width, unsigned height, bool depth, bool stencil,
                               bool bottom_left_origin, std::string& error);
    uintptr_t hw_framebuffer() const { return fbo_; }
    void present_hw_frame(unsigned width, unsigned height);
    // Fotograma en una textura ajena (la imagen de Vulkan compartida), fila 0 arriba.
    void present_external_frame(unsigned texture, unsigned tex_w, unsigned tex_h, unsigned width, unsigned height);
    void release_hw_framebuffer();

    // Olvida el último fotograma (pantalla en negro hasta el siguiente).
    void clear_frame() { has_frame_ = false; using_hw_frame_ = false; ext_tex_ = 0; }

    // Aviso superpuesto en la esquina superior izquierda (XRGB8888, filas de arriba abajo).
    void set_overlay(const uint32_t* pixels, int width, int height);
    void clear_overlay() { has_overlay_ = false; }
    void set_overlay_centered(bool centered) { overlay_centered_ = centered; }

    // Imagen suave (interpolada) o nítida (píxeles tal cual).
    // Filtro de imagen: 0 píxeles nítidos, 1 suave, 2 píxeles exactos, 3 líneas de TV, 4 rejilla LCD.
    enum Filter { FilterSharp, FilterSmooth, FilterNearest, FilterScanlines, FilterLcd, FilterCount };
    void set_filter(int filter) { filter_ = filter; }
    int filter() const { return filter_; }
    // Píxeles de la imagen por cada píxel de la consola (la resolución interna de 3DS).
    void set_native_scale(int scale) { native_scale_ = scale < 1 ? 1 : scale; }

    // Dibuja en el framebuffer `target_fbo` de tamaño w x h (píxeles reales).
    // Qué parte de la imagen dibujar. Las partes suponen la disposición "arriba y abajo"
    // (pantalla superior en la mitad de arriba; la inferior, 4:3, centrada abajo).
    enum Region { RegionAll, RegionTop, RegionBottom };
    void draw(int width, int height, unsigned target_fbo = 0, int region = RegionAll, unsigned vao = 0);
    // Para capturas y vídeo: dibuja el juego entero en otro FBO, sin avisos y sin cambiar la zona del ratón.
    void draw_offscreen(int width, int height, unsigned target_fbo);
    // Imagen del juego (RGBA de arriba abajo) al tamaño pedido. Necesita el contexto OpenGL activo.
    bool capture_game(int width, int height, std::vector<uint8_t>& rgba);
    // Tamaño natural de la imagen del juego, ya con su relación de aspecto (0 si no hay imagen).
    void game_size(int& width, int& height) const;
    // VAO vacío para dibujar desde otro contexto compartido (los VAO no se comparten).
    unsigned create_vao();
    void delete_vao(unsigned vao);
    // Relación de aspecto de una parte de la imagen (0 si aún no hay imagen).
    float region_aspect(int region) const;

    // Lee lo que hay dibujado (tras draw, antes de intercambiar buffers). RGBA, de arriba abajo.
    bool read_pixels(int width, int height, std::vector<uint8_t>& rgba);

    // Zona donde se dibuja la imagen, en píxeles de ventana (para el ratón / pantalla táctil).
    // Dónde está la imagen completa en la ventana que recibe el ratón (para la pantalla táctil).
    ViewRect viewport() const { return pointer_viewport_; }

    int gl_major() const { return gl_major_; }
    int gl_minor() const { return gl_minor_; }

private:
    void ensure_texture(unsigned width, unsigned height);
    void reset_gl_state(unsigned target_fbo);
    void unbind_all();

    int gl_major_ = 0, gl_minor_ = 0;
    unsigned program_ = 0, vao_ = 0;
    int u_tex_scale_ = -1, u_flip_y_ = -1, u_filter_ = -1, u_tex_size_ = -1, u_scale_ = -1, u_native_ = -1;
    int filter_ = FilterSharp;
    int native_scale_ = 1;

    // Textura para fotogramas de software
    unsigned texture_ = 0, tex_w_ = 0, tex_h_ = 0;

    // Framebuffer para el modo GPU
    unsigned fbo_ = 0, fbo_texture_ = 0, fbo_depth_ = 0, fbo_w_ = 0, fbo_h_ = 0;
    bool fbo_bottom_left_ = true;

    // Aviso superpuesto
    unsigned overlay_tex_ = 0;
    int overlay_w_ = 0, overlay_h_ = 0;
    bool has_overlay_ = false;
    bool overlay_centered_ = false;

    bool using_hw_frame_ = false;
    unsigned frame_w_ = 0, frame_h_ = 0;
    unsigned cap_fbo_ = 0, cap_tex_ = 0;
    int cap_w_ = 0, cap_h_ = 0;
    bool has_frame_ = false;
    unsigned ext_tex_ = 0, ext_w_ = 0, ext_h_ = 0;
    retro_game_geometry geometry_{};
    ViewRect viewport_, pointer_viewport_;
    void region_rect(int region, float& x, float& y, float& w, float& h) const;
    int u_tex_offset_ = -1;
};
