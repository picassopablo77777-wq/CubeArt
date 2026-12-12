#include "geometry.h"

#include <stdlib.h>

namespace {

// Раскладка граней в координатах платы (оси MPU6050).
// normal — куда смотрит грань; col — куда растёт индекс внутри строки (0→1→2);
// row — куда идут строки (0→3→6).
// Если змейка «прыгает» через рёбра неправильно, исправлять нужно здесь
// (проверка: меню игр → белая грань «Раскладка»).
struct FaceLayout { IVec normal, col, row; };

const FaceLayout LAYOUT[FACES_COUNT] = {
    {{ 0,  0, -1}, { 0, -1,  0}, {-1,  0,  0}},   // грань 0: -Z (Верх)
    {{ 0, -1,  0}, { 1,  0,  0}, { 0,  0,  1}},   // грань 1: -Y (Лево)
    {{ 1,  0,  0}, { 0,  1,  0}, { 0,  0,  1}},   // грань 2: +X (Зад)
    {{ 0,  1,  0}, {-1,  0,  0}, { 0,  0,  1}},   // грань 3: +Y (Право)
    {{-1,  0,  0}, { 0, -1,  0}, { 0,  0,  1}},   // грань 4: -X (Перед)
    {{ 0,  0,  1}, { 0,  1,  0}, {-1,  0,  0}},   // грань 5: +Z (Низ)
};

Sticker stickers[TOTAL_LEDS];
int8_t lookup[27 * FACES_COUNT];    // (кубик, грань) -> пиксель
int8_t neighbors[TOTAL_LEDS][8];
uint8_t neighbor_count[TOTAL_LEDS];

int cell_key(IVec c) { return (c.x + 1) * 9 + (c.y + 1) * 3 + (c.z + 1); }

IVec scaled(IVec v, int k) { return {(int8_t)(v.x * k), (int8_t)(v.y * k), (int8_t)(v.z * k)}; }

bool inside(IVec c) { return abs(c.x) <= 1 && abs(c.y) <= 1 && abs(c.z) <= 1; }

void add_neighbor(int p, int q) {
    if (q < 0 || q == p) return;
    for (int i = 0; i < neighbor_count[p]; i++) if (neighbors[p][i] == q) return;
    if (neighbor_count[p] < 8) neighbors[p][neighbor_count[p]++] = q;
}

} // namespace

void geometry_init() {
    for (int i = 0; i < (int)sizeof(lookup); i++) lookup[i] = -1;

    for (int f = 0; f < FACES_COUNT; f++) {
        for (int k = 0; k < LEDS_PER_FACE; k++) {
            int r = k / 3, c = k % 3;
            if (LED_SERPENTINE && (r % 2 == 1)) c = 2 - c;
            const FaceLayout &L = LAYOUT[f];
            IVec cell = L.normal + scaled(L.col, c - 1) + scaled(L.row, r - 1);
            int p = f * LEDS_PER_FACE + k;
            stickers[p] = {cell, L.normal};
            lookup[cell_key(cell) * FACES_COUNT + f] = p;
        }
    }

    // Соседи: 4 шага по осям + диагонали (два шага подряд)
    for (int p = 0; p < TOTAL_LEDS; p++) {
        IVec n = stickers[p].n;
        IVec axes[4];
        int a = 0;
        const IVec all[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
        for (const IVec &d : all) if (!(d == n) && !(d == -n)) axes[a++] = d;

        for (int i = 0; i < 4; i++) {
            Sticker s = stickers[p];
            IVec d = axes[i];
            sticker_step(&s, &d);
            add_neighbor(p, sticker_pixel(s));
            for (int j = 0; j < 4; j++) {          // диагональ: сначала по оси i, потом по перпендикулярной j
                if (axes[j] == axes[i] || axes[j] == -axes[i]) continue;
                Sticker s2 = s;
                IVec d2 = axes[j];
                // если перешли через ребро, ось j всё ещё касательная (она перпендикулярна ребру не была)
                if (s2.n == d2 || s2.n == -d2) continue;
                sticker_step(&s2, &d2);
                add_neighbor(p, sticker_pixel(s2));
            }
        }
    }
}

Vec3 face_normal(int face) { return to_vec3(LAYOUT[face].normal); }
IVec face_normal_i(int face) { return LAYOUT[face].normal; }

int face_of_normal(IVec n) {
    for (int f = 0; f < FACES_COUNT; f++) if (LAYOUT[f].normal == n) return f;
    return -1;
}

void face_axes(int face, IVec *col, IVec *row) {
    *col = LAYOUT[face].col;
    *row = LAYOUT[face].row;
}

Sticker pixel_sticker(int pixel) { return stickers[pixel]; }

int sticker_pixel(const Sticker &s) {
    int f = face_of_normal(s.n);
    if (f < 0 || !inside(s.cell)) return -1;
    return lookup[cell_key(s.cell) * FACES_COUNT + f];
}

void sticker_step(Sticker *s, IVec *dir) {
    IVec next = s->cell + *dir;
    if (inside(next)) {
        s->cell = next;
    } else {               // ребро: остаёмся на том же кубике, переходим на грань dir
        IVec old_n = s->n;
        s->n = *dir;
        *dir = -old_n;
    }
}

Vec3 pixel_position(int pixel) {
    const Sticker &s = stickers[pixel];
    return {s.cell.x + 0.5f * s.n.x, s.cell.y + 0.5f * s.n.y, s.cell.z + 0.5f * s.n.z};
}

int pixel_neighbors(int pixel, int out[8]) {
    for (int i = 0; i < neighbor_count[pixel]; i++) out[i] = neighbors[pixel][i];
    return neighbor_count[pixel];
}

int face_up(Vec3 up, float min_cos) {
    int best = -1;
    float best_dot = min_cos;
    for (int f = 0; f < FACES_COUNT; f++) {
        float d = vec_dot(face_normal(f), up);
        if (d > best_dot) { best_dot = d; best = f; }
    }
    return best;
}

bool FlipSelector::update(Vec3 up, uint32_t now_ms, uint8_t *level) {
    int f = face_up(up, FLIP_FACE_COS);
    if (f != candidate_) {
        candidate_ = f;
        since_ms_ = now_ms;
    }
    // Зійшли з грані (нахилили, поставили на кут) — запам'ятовуємо коли
    if (on_face_ && f != last_face_) {
        on_face_ = false;
        left_ms_ = now_ms;
    }
    if (candidate_ < 0 || now_ms - since_ms_ < FLIP_STABLE_MS) return false;
    if (on_face_) return false;                         // уже стоїть на цій грані

    int prev = last_face_;
    bool flip = prev >= 0 && prev != candidate_ && now_ms - left_ms_ < FLIP_WINDOW_MS;
    last_face_ = candidate_;
    on_face_ = true;
    if (flip) *level = (uint8_t)candidate_;
    return flip;
}

bool FaceTracker::update(Vec3 up, uint32_t now_ms) {
    int f = face_up(up);
    if (f != candidate_) {
        candidate_ = f;
        since_ms_ = now_ms;
    }
    if (candidate_ != stable_ && now_ms - since_ms_ >= FACE_STABLE_MS) {
        stable_ = candidate_;
        return true;
    }
    return false;
}
