/*
 * FPS PS2 v5 CS 1.6 EDITION - SINGLE FILE main.c (PS2 fisica 32 MB RAM / PCSX2)
 * ps2dev puro: gsKit + dmaKit + libpad. Sin malloc, 60 FPS.
 * Carga dinamica estatica de ak47.obj y ak47.mtl sueltos en la misma carpeta del .elf.
 */

#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <libpad.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define NEAR_Z          0.12f
#define VM_NEAR_Z       0.04f
#define EYE_H           1.70f
#define ARENA           220.0f
#define GROUND_CELLS    10
#define GRAVITY         22.0f
#define JUMP_V          8.2f
#define MAX_SPD         7.2f
#define WALK_SPD        3.1f
#define SPRINT_SPD      10.2f
#define DT              (1.0f / 60.0f)

#define SKY_R           106
#define SKY_G           190
#define SKY_B           250
#define GROUND_R        52
#define GROUND_G        208
#define GROUND_B        86
#define FOG_START       62.0f
#define FOG_FAR         215.0f

#define SPAWN_X         0.0f
#define SPAWN_Z         -14.0f
#define ENEMY_SPAWN_X   0.0f
#define ENEMY_SPAWN_Z   16.0f

#define MAX_OBJ_VERTS   4096
#define MAX_OBJ_TRIS    4096
#define MAX_OBJ_MATS    32
#define MAX_VM_TRI      4096
#define MAX_ENEMY_FACES 160
#define NBOX_OF(arr)    ((int)(sizeof(arr) / sizeof((arr)[0])))

typedef struct {
    float x, y, z;
} V3;

typedef struct {
    char name[48];
    unsigned char r, g, b;
} ObjMat;

typedef struct {
    V3 a, b, c;
    unsigned char r, g, b;
} ObjTri;

typedef struct {
    float x0, y0, z0;
    float x1, y1, z1;
    unsigned char r, g, b;
} WeaponBox;

typedef struct {
    V3 a, b, c;
    float depth;
    u64 color;
    unsigned char edges;
} SortedTri;

typedef struct {
    V3 v[4];
    float depth;
    u64 color;
    unsigned char edges;
} WorldFace;

typedef struct {
    float x0, y0, z0;
    float x1, y1, z1;
    unsigned char r, g, b;
    unsigned char is_head;
    unsigned char group;
} EnemyPart;

typedef struct {
    float x, z;
    float yaw;
    int hp;
    int alive;
    float respawn_timer;
    float hit_flash;
    float strafe_phase;
    float walk_phase;
    int kills;
    int headshots;
} EnemyState;

typedef enum {
    RENDER_XRAY = 0,
    RENDER_WIREFRAME = 1,
    RENDER_SOLID = 2
} RenderMode;

typedef enum {
    ANIM_IDLE = 0,
    ANIM_INSPECT,
    ANIM_RELOAD
} WeaponAnim;

static char padBuf[256] __attribute__((aligned(64)));
static u32 prev_btns = 0;
static GSGLOBAL *gs = NULL;
static float base_focal = 360.0f;
static float focal = 360.0f;

static V3 g_obj_verts[MAX_OBJ_VERTS];
static int g_obj_nverts = 0;
static ObjMat g_obj_mats[MAX_OBJ_MATS];
static int g_obj_nmats = 0;
static ObjTri g_ak_tris[MAX_OBJ_TRIS];
static int g_ak_ntris = 0;
static int g_ak_loaded = 0;
static char g_base_dir[256] = "";

static SortedTri g_vm_sorted[MAX_VM_TRI];
static WorldFace g_enemy_faces[MAX_ENEMY_FACES];
static int g_enemy_nfaces = 0;

static float cam_x = SPAWN_X, cam_y = EYE_H, cam_z = SPAWN_Z;
static float foot_y = 0.0f, vx = 0.0f, vy = 0.0f, vz = 0.0f;
static float yaw = 0.0f, pitch = 0.02f;
static float sin_y = 0.0f, cos_y = 1.0f, sin_p = 0.0f, cos_p = 1.0f;
static float move_spd = 0.0f, move_time = 0.0f;
static int on_ground = 1, is_walking = 0, is_sprinting = 0;
static RenderMode g_mode = RENDER_SOLID;
static float g_time_s = 0.0f;

static int ak_ammo = 30;
static int ak_reserve = 90;
static WeaponAnim w_anim = ANIM_IDLE;
static float w_time = 0.0f, w_dur = 0.0f, w_equip = 0.0f;
static float fire_cd = 0.0f, recoil_kick = 0.0f, muzzle_flash = 0.0f;
static float hit_marker = 0.0f;
static int last_headshot = 0;

static V3 tracer_a, tracer_b;
static float tracer_timer = 0.0f;

static EnemyState g_enemy;
static u32 g_rng = 0x1337C516u;

static const WeaponBox g_ak_fallback[] = {
    { -0.022f, -0.035f, -0.22f,  0.022f,  0.035f,  0.08f,  45,  48,  52 },
    { -0.018f, -0.028f,  0.08f,  0.018f,  0.026f,  0.28f, 138,  82,  42 },
    { -0.014f, -0.140f, -0.02f,  0.014f, -0.035f,  0.05f, 165,  95,  45 },
    { -0.008f,  0.005f,  0.28f,  0.008f,  0.022f,  0.52f,  35,  38,  42 },
    { -0.020f, -0.045f, -0.44f,  0.020f,  0.020f, -0.22f, 138,  82,  42 }
};

static const EnemyPart g_enemy_parts[] = {
    { -0.22f, 0.85f, -0.13f,  0.22f, 1.48f,  0.13f,  62,  82, 110, 0, 0 },
    { -0.13f, 1.50f, -0.13f,  0.13f, 1.78f,  0.13f, 215, 175, 145, 1, 1 },
    { -0.14f, 1.66f, -0.14f,  0.14f, 1.80f,  0.14f,  48,  62,  46, 1, 1 },
    { -0.20f, 0.00f, -0.10f, -0.03f, 0.85f,  0.10f,  44,  52,  66, 0, 2 },
    {  0.03f, 0.00f, -0.10f,  0.20f, 0.85f,  0.10f,  44,  52,  66, 0, 3 },
    { -0.34f, 0.92f, -0.08f, -0.22f, 1.45f,  0.08f,  62,  82, 110, 0, 4 },
    {  0.22f, 0.92f, -0.08f,  0.34f, 1.45f,  0.08f,  62,  82, 110, 0, 5 }
};

static inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline unsigned char clamp_u8(int v) {
    return (unsigned char)((v < 0) ? 0 : ((v > 255) ? 255 : v));
}

static float frand_sym(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return ((float)((g_rng >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
}

static V3 v3_sub(V3 a, V3 b) {
    V3 r = { a.x - b.x, a.y - b.y, a.z - b.z };
    return r;
}

static V3 v3_cross(V3 a, V3 b) {
    V3 r = {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
    return r;
}

static V3 v3_norm(V3 v) {
    float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (l > 1e-6f) {
        float inv = 1.0f / l;
        v.x *= inv; v.y *= inv; v.z *= inv;
    }
    return v;
}

static V3 rot_euler(V3 p, float rx, float ry, float rz) {
    float cx = cosf(rx), sx = sinf(rx);
    float cy = cosf(ry), sy = sinf(ry);
    float cz = cosf(rz), sz = sinf(rz);
    float y1 = p.y * cx - p.z * sx;
    float z1 = p.y * sx + p.z * cx;
    float x2 = p.x * cy + z1 * sy;
    float z2 = -p.x * sy + z1 * cy;
    V3 out = { x2 * cz - y1 * sz, x2 * sz + y1 * cz, z2 };
    return out;
}

static void extract_base_dir(const char *argv0) {
    g_base_dir[0] = '\0';
    if (!argv0 || !argv0[0]) return;
    strncpy(g_base_dir, argv0, sizeof(g_base_dir) - 1);
    g_base_dir[sizeof(g_base_dir) - 1] = '\0';

    char *last_slash = strrchr(g_base_dir, '/');
    char *last_bslash = strrchr(g_base_dir, '\\');
    char *last_colon = strrchr(g_base_dir, ':');
    char *cut = last_slash;
    if (last_bslash && (!cut || last_bslash > cut)) cut = last_bslash;
    if (last_colon && (!cut || last_colon > cut)) cut = last_colon;

    if (cut) {
        *(cut + 1) = '\0';
    } else {
        g_base_dir[0] = '\0';
    }
}

static FILE *open_asset_file(const char *filename) {
    char path[320];
    FILE *f = NULL;

    if (g_base_dir[0] != '\0') {
        snprintf(path, sizeof(path), "%s%s", g_base_dir, filename);
        f = fopen(path, "rb");
        if (f) return f;
    }

    f = fopen(filename, "rb");
    if (f) return f;

    snprintf(path, sizeof(path), "mass:%s", filename);
    f = fopen(path, "rb");
    if (f) return f;

    snprintf(path, sizeof(path), "host:%s", filename);
    f = fopen(path, "rb");
    return f;
}

static int find_material(const char *name) {
    for (int i = 0; i < g_obj_nmats; i++) {
        if (strcmp(g_obj_mats[i].name, name) == 0) return i;
    }
    return -1;
}

static void load_mtl_file(const char *filename) {
    FILE *f = open_asset_file(filename);
    if (!f) return;

    char line[256];
    int cur = -1;
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\r' || *p == '\n' || *p == '\0') continue;

        if (strncmp(p, "newmtl ", 7) == 0) {
            if (g_obj_nmats < MAX_OBJ_MATS) {
                cur = g_obj_nmats++;
                char *name = p + 7;
                while (*name == ' ' || *name == '\t') name++;
                size_t len = strcspn(name, " \t\r\n");
                if (len >= sizeof(g_obj_mats[cur].name)) len = sizeof(g_obj_mats[cur].name) - 1;
                memcpy(g_obj_mats[cur].name, name, len);
                g_obj_mats[cur].name[len] = '\0';
                g_obj_mats[cur].r = 115;
                g_obj_mats[cur].g = 118;
                g_obj_mats[cur].b = 124;
            } else {
                cur = -1;
            }
        } else if (strncmp(p, "Kd ", 3) == 0 && cur >= 0) {
            float r = 0.5f, g = 0.5f, b = 0.5f;
            if (sscanf(p + 3, "%f %f %f", &r, &g, &b) == 3) {
                g_obj_mats[cur].r = clamp_u8((int)(r * 255.0f));
                g_obj_mats[cur].g = clamp_u8((int)(g * 255.0f));
                g_obj_mats[cur].b = clamp_u8((int)(b * 255.0f));
            }
        }
    }
    fclose(f);
}

static int parse_face_vert_idx(const char *tok) {
    int idx = 0;
    if (sscanf(tok, "%d", &idx) != 1) return -1;
    if (idx < 0) idx = g_obj_nverts + idx;
    else idx = idx - 1;
    if (idx < 0 || idx >= g_obj_nverts) return -1;
    return idx;
}

static void load_ak47_obj_mtl(void) {
    g_obj_nverts = 0;
    g_obj_nmats = 0;
    g_ak_ntris = 0;
    g_ak_loaded = 0;

    load_mtl_file("ak47.mtl");

    FILE *f = open_asset_file("ak47.obj");
    if (!f) return;

    char line[512];
    int active_mat = -1;

    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\r' || *p == '\n' || *p == '\0') continue;

        if (strncmp(p, "mtllib ", 7) == 0 && g_obj_nmats == 0) {
            char mtlname[128];
            char *m = p + 7;
            while (*m == ' ' || *m == '\t') m++;
            size_t len = strcspn(m, " \t\r\n");
            if (len > 0 && len < sizeof(mtlname)) {
                memcpy(mtlname, m, len);
                mtlname[len] = '\0';
                load_mtl_file(mtlname);
            }
        } else if (strncmp(p, "usemtl ", 7) == 0) {
            char mname[48];
            char *m = p + 7;
            while (*m == ' ' || *m == '\t') m++;
