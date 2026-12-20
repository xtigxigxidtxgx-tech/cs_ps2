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

#define NEAR_Z 0.12f
#define VM_NEAR_Z 0.04f
#define EYE_H 1.70f
#define ARENA 220.0f
#define GROUND_CELLS 10
#define GRAVITY 22.0f
#define JUMP_V 8.2f
#define MAX_SPD 7.2f
#define WALK_SPD 3.1f
#define SPRINT_SPD 10.2f
#define DT (1.0f / 60.0f)

#define SKY_R 106
#define SKY_G 190
#define SKY_B 250
#define GROUND_R 52
#define GROUND_G 208
#define GROUND_B 86
#define FOG_START 62.0f
#define FOG_FAR 215.0f

#define SPAWN_X 0.0f
#define SPAWN_Z -14.0f
#define ENEMY_SPAWN_X 0.0f
#define ENEMY_SPAWN_Z 16.0f

#define MAX_OBJ_VERTS 4096
#define MAX_OBJ_TRIS 4096
#define MAX_OBJ_MATS 32
#define MAX_VM_TRI 4096
#define MAX_ENEMY_FACES 160

typedef struct { float x, y, z; } V3;
typedef struct { char name[48]; unsigned char cr, cg, cb; } ObjMat;
typedef struct { V3 a, b, c; unsigned char cr, cg, cb; } ObjTri;
typedef struct { float x0, y0, z0, x1, y1, z1; unsigned char cr, cg, cb; } WeaponBox;
typedef struct { V3 a, b, c; float depth; u64 color; unsigned char edges; } SortedTri;
typedef struct { V3 v0, v1, v2, v3; float depth; u64 color; unsigned char edges; } WorldFace;
typedef struct { float x0, y0, z0, x1, y1, z1; unsigned char cr, cg, cb, is_head, group; } EnemyPart;
typedef struct {
    float x, z, yaw;
    int hp, alive;
    float respawn_timer, hit_flash, strafe_phase, walk_phase;
    int kills, headshots;
} EnemyState;

typedef enum { RENDER_XRAY = 0, RENDER_WIREFRAME = 1, RENDER_SOLID = 2 } RenderMode;
typedef enum { ANIM_IDLE = 0, ANIM_INSPECT, ANIM_RELOAD } WeaponAnim;

static char padBuf[256] __attribute__((aligned(64)));
static u32 prev_btns = 0;
static GSGLOBAL *gs = NULL;
static float base_focal = 360.0f, focal = 360.0f;

static V3 g_obj_verts[MAX_OBJ_VERTS];
static int g_obj_nverts = 0;
static ObjMat g_obj_mats[MAX_OBJ_MATS];
static int g_obj_nmats = 0;
static ObjTri g_ak_tris[MAX_OBJ_TRIS];
static int g_ak_ntris = 0, g_ak_loaded = 0;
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

static int ak_ammo = 30, ak_reserve = 90;
static WeaponAnim w_anim = ANIM_IDLE;
static float w_time = 0.0f, w_dur = 0.0f, w_equip = 0.0f;
static float fire_cd = 0.0f, recoil_kick = 0.0f, muzzle_flash = 0.0f, hit_marker = 0.0f;
static int last_headshot = 0;

static V3 tracer_a, tracer_b;
static float tracer_timer = 0.0f;
static EnemyState g_enemy;
static u32 g_rng = 0x1337C516u;

static const WeaponBox g_ak_fallback[5] = {
    { -0.022f, -0.035f, -0.22f,  0.022f,  0.035f,  0.08f,  45,  48,  52 },
    { -0.018f, -0.028f,  0.08f,  0.018f,  0.026f,  0.28f, 138,  82,  42 },
    { -0.014f, -0.140f, -0.02f,  0.014f, -0.035f,  0.05f, 165,  95,  45 },
    { -0.008f,  0.005f,  0.28f,  0.008f,  0.022f,  0.52f,  35,  38,  42 },
    { -0.020f, -0.045f, -0.44f,  0.020f,  0.020f, -0.22f, 138,  82,  42 }
};

static const EnemyPart g_enemy_parts[7] = {
    { -0.22f, 0.85f, -0.13f,  0.22f, 1.48f,  0.13f,  62,  82, 110, 0, 0 },
    { -0.13f, 1.50f, -0.13f,  0.13f, 1.78f,  0.13f, 215, 175, 145, 1, 1 },
    { -0.14f, 1.66f, -0.14f,  0.14f, 1.80f,  0.14f,  48,  62,  46, 1, 1 },
    { -0.20f, 0.00f, -0.10f, -0.03f, 0.85f,  0.10f,  44,  52,  66, 0, 2 },
    {  0.03f, 0.00f, -0.10f,  0.20f, 0.85f,  0.10f,  44,  52,  66, 0, 3 },
    { -0.34f, 0.92f, -0.08f, -0.22f, 1.45f,  0.08f,  62,  82, 110, 0, 4 },
    {  0.22f, 0.92f, -0.08f,  0.34f, 1.45f,  0.08f,  62,  82, 110, 0, 5 }
};
static inline float clampf(float v, float lo, float hi) { return (v < lo) ? lo : ((v > hi) ? hi : v); }
static inline unsigned char clamp_u8(int v) { return (unsigned char)((v < 0) ? 0 : ((v > 255) ? 255 : v)); }

static float frand_sym(void) {
    g_rng = g_rng * 1664525u + 1013904223u;
    return ((float)((g_rng >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
}

static V3 v3_sub(V3 a, V3 b) { V3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static V3 v3_cross(V3 a, V3 b) {
    V3 r = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
    return r;
}
static V3 v3_norm(V3 v) {
    float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (l > 1e-6f) { float inv = 1.0f / l; v.x *= inv; v.y *= inv; v.z *= inv; }
    return v;
}

static V3 rot_euler(V3 p, float rx, float ry, float rz) {
    float cx = cosf(rx), sx = sinf(rx), cy = cosf(ry), sy = sinf(ry), cz = cosf(rz), sz = sinf(rz);
    float y1 = p.y * cx - p.z * sx, z1 = p.y * sx + p.z * cx;
    float x2 = p.x * cy + z1 * sy, z2 = -p.x * sy + z1 * cy;
    V3 out = { x2 * cz - y1 * sz, x2 * sz + y1 * cz, z2 };
    return out;
}

static void extract_base_dir(const char *argv0) {
    *g_base_dir = '\0';
    if (!argv0 || !(*argv0)) return;
    strncpy(g_base_dir, argv0, sizeof(g_base_dir) - 1);
    *(g_base_dir + sizeof(g_base_dir) - 1) = '\0';
    char *cut = strrchr(g_base_dir, '/');
    char *bs = strrchr(g_base_dir, '\\');
    char *col = strrchr(g_base_dir, ':');
    if (bs && (!cut || bs > cut)) cut = bs;
    if (col && (!cut || col > cut)) cut = col;
    if (cut) *(cut + 1) = '\0';
    else *g_base_dir = '\0';
}

static FILE *open_asset_file(const char *filename) {
    char path[320];
    FILE *f = NULL;
    if (*g_base_dir != '\0') {
        snprintf(path, sizeof(path), "%s%s", g_base_dir, filename);
        if ((f = fopen(path, "rb")) != NULL) return f;
    }
    if ((f = fopen(filename, "rb")) != NULL) return f;
    snprintf(path, sizeof(path), "mass:%s", filename);
    if ((f = fopen(path, "rb")) != NULL) return f;
    snprintf(path, sizeof(path), "host:%s", filename);
    return fopen(path, "rb");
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
                *(g_obj_mats[cur].name + len) = '\0';
                g_obj_mats[cur].cr = 115; g_obj_mats[cur].cg = 118; g_obj_mats[cur].cb = 124;
            } else cur = -1;
        } else if (strncmp(p, "Kd ", 3) == 0 && cur >= 0) {
            float r = 0.5f, g = 0.5f, b = 0.5f;
            if (sscanf(p + 3, "%f %f %f", &r, &g, &b) == 3) {
                g_obj_mats[cur].cr = clamp_u8((int)(r * 255.0f));
                g_obj_mats[cur].cg = clamp_u8((int)(g * 255.0f));
                g_obj_mats[cur].cb = clamp_u8((int)(b * 255.0f));
            }
        }
    }
    fclose(f);
}

static int parse_face_vert_idx(const char *tok) {
    int idx = 0;
    if (sscanf(tok, "%d", &idx) != 1) return -1;
    idx = (idx < 0) ? (g_obj_nverts + idx) : (idx - 1);
    return (idx < 0 || idx >= g_obj_nverts) ? -1 : idx;
}

static void expand_bounds(V3 p, float *minx, float *miny, float *minz, float *maxx, float *maxy, float *maxz) {
    if (p.x < *minx) *minx = p.x;
    if (p.y < *miny) *miny = p.y;
    if (p.z < *minz) *minz = p.z;
    if (p.x > *maxx) *maxx = p.x;
    if (p.y > *maxy) *maxy = p.y;
    if (p.z > *maxz) *maxz = p.z;
}

static void normalize_pt(V3 *p, float cx, float cy, float cz, float scale, int align_x_to_z) {
    float px = (p->x - cx) * scale;
    float py = (p->y - cy) * scale;
    float pz = (p->z - cz) * scale;
    if (align_x_to_z) { p->x = -pz; p->y = py; p->z = px; }
    else { p->x = px; p->y = py; p->z = pz; }
}

static void load_ak47_obj_mtl(void) {
    g_obj_nverts = 0; g_obj_nmats = 0; g_ak_ntris = 0; g_ak_loaded = 0;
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
            char mtlname[128], *m = p + 7;
            while (*m == ' ' || *m == '\t') m++;
            size_t len = strcspn(m, " \t\r\n");
            if (len > 0 && len < sizeof(mtlname)) {
                memcpy(mtlname, m, len); *(mtlname + len) = '\0';
                load_mtl_file(mtlname);
            }
        } else if (strncmp(p, "usemtl ", 7) == 0) {
            char mname[48], *m = p + 7;
            while (*m == ' ' || *m == '\t') m++;
            size_t len = strcspn(m, " \t\r\n");
            if (len >= sizeof(mname)) len = sizeof(mname) - 1;
            memcpy(mname, m, len); *(mname + len) = '\0';
            active_mat = find_material(mname);
        } else if (*p == 'v' && (*(p + 1) == ' ' || *(p + 1) == '\t')) {
            if (g_obj_nverts < MAX_OBJ_VERTS) {
                float x, y, z;
                if (sscanf(p + 2, "%f %f %f", &x, &y, &z) == 3) {
                    g_obj_verts[g_obj_nverts].x = x;
                    g_obj_verts[g_obj_nverts].y = y;
                    g_obj_verts[g_obj_nverts].z = z;
                    g_obj_nverts++;
                }
            }
        } else if (*p == 'f' && (*(p + 1) == ' ' || *(p + 1) == '\t')) {
            int fidx[16], fcount = 0;
            char *tok = strtok(p + 2, " \t\r\n");
            while (tok && fcount < 16) {
                int vi = parse_face_vert_idx(tok);
                if (vi >= 0) *(fidx + fcount++) = vi;
                tok = strtok(NULL, " \t\r\n");
            }
            unsigned char mr = 128, mg = 115, mb = 98;
            if (active_mat >= 0) {
                mr = g_obj_mats[active_mat].cr;
                mg = g_obj_mats[active_mat].cg;
                mb = g_obj_mats[active_mat].cb;
            }
            for (int k = 1; k + 1 < fcount; k++) {
                if (g_ak_ntris >= MAX_OBJ_TRIS) break;
                ObjTri *t = &g_ak_tris[g_ak_ntris++];
                t->a = g_obj_verts[*fidx];
                t->b = g_obj_verts[*(fidx + k)];
                t->c = g_obj_verts[*(fidx + k + 1)];
                V3 n = v3_norm(v3_cross(v3_sub(t->b, t->a), v3_sub(t->c, t->a)));
                float light = 0.62f + 0.38f * clampf(n.y * 0.7f + n.x * 0.4f - n.z * 0.3f, -0.5f, 1.0f);
                t->cr = clamp_u8((int)((float)mr * light));
                t->cg = clamp_u8((int)((float)mg * light));
                t->cb = clamp_u8((int)((float)mb * light));
            }
        }
    }
    fclose(f);
    if (g_ak_ntris <= 0) return;

    float minx = 1e9f, miny = 1e9f, minz = 1e9f, maxx = -1e9f, maxy = -1e9f, maxz = -1e9f;
    for (int i = 0; i < g_ak_ntris; i++) {
        expand_bounds(g_ak_tris[i].a, &minx, &miny, &minz, &maxx, &maxy, &maxz);
        expand_bounds(g_ak_tris[i].b, &minx, &miny, &minz, &maxx, &maxy, &maxz);
        expand_bounds(g_ak_tris[i].c, &minx, &miny, &minz, &maxx, &maxy, &maxz);
    }
    float dx = maxx - minx, dy = maxy - miny, dz = maxz - minz;
    float max_dim = (dx > dy) ? dx : dy;
    if (dz > max_dim) max_dim = dz;
    if (max_dim < 1e-5f) max_dim = 1.0f;

    float scale = 0.78f / max_dim;
    float cx = 0.5f * (minx + maxx), cy = 0.5f * (miny + maxy), cz = 0.5f * (minz + maxz);
    int align_x_to_z = (dx > dz * 1.35f) ? 1 : 0;

    for (int i = 0; i < g_ak_ntris; i++) {
        normalize_pt(&g_ak_tris[i].a, cx, cy, cz, scale, align_x_to_z);
        normalize_pt(&g_ak_tris[i].b, cx, cy, cz, scale, align_x_to_z);
        normalize_pt(&g_ak_tris[i].c, cx, cy, cz, scale, align_x_to_z);
    }
    g_ak_loaded = 1;
}
static u64 make_rgba(unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    return GS_SETREG_RGBAQ(r, g, b, a, 0x00);
}

static u64 apply_fog_color(unsigned char r, unsigned char g, unsigned char b, float dist) {
    if (dist <= FOG_START) return make_rgba(r, g, b, 0x80);
    float t = clampf((dist - FOG_START) / (FOG_FAR - FOG_START), 0.0f, 1.0f);
    return make_rgba((unsigned char)(r * (1.0f - t) + SKY_R * t),
                     (unsigned char)(g * (1.0f - t) + SKY_G * t),
                     (unsigned char)(b * (1.0f - t) + SKY_B * t), 0x80);
}

static V3 world_to_view(V3 p) {
    float dx = p.x - cam_x, dy = p.y - cam_y, dz = p.z - cam_z;
    float rx = dx * cos_y - dz * sin_y, rz = dx * sin_y + dz * cos_y;
    V3 v = { rx, dy * cos_p - rz * sin_p, dy * sin_p + rz * cos_p };
    return v;
}

static int project_pt(V3 v, float near_z, float *sx, float *sy) {
    if (v.z <= near_z) return 0;
    float inv = focal / v.z;
    *sx = (float)gs->Width * 0.5f + v.x * inv;
    *sy = (float)gs->Height * 0.5f - v.y * inv;
    return 1;
}

static void draw_line_2d(float x0, float y0, float x1, float y1, int z, u64 col) {
    if (x0 < -400.0f || x0 > 1200.0f || x1 < -400.0f || x1 > 1200.0f) return;
    if (y0 < -400.0f || y0 > 1000.0f || y1 < -400.0f || y1 > 1000.0f) return;
    gsKit_prim_line(gs, x0, y0, x1, y1, z, col);
}

static void draw_tri_3d(V3 a, V3 b, V3 c, float near_z, int zbuf, u64 col, unsigned char edges) {
    float x0, y0, x1, y1, x2, y2;
    if (!project_pt(a, near_z, &x0, &y0) || !project_pt(b, near_z, &x1, &y1) || !project_pt(c, near_z, &x2, &y2)) return;
    if (g_mode != RENDER_WIREFRAME) gsKit_prim_triangle(gs, x0, y0, x1, y1, x2, y2, zbuf, col);
    if (g_mode == RENDER_WIREFRAME || (g_mode == RENDER_XRAY && edges)) {
        u64 ecol = (g_mode == RENDER_WIREFRAME) ? make_rgba(80, 255, 140, 0x80) : make_rgba(20, 30, 25, 0x80);
        draw_line_2d(x0, y0, x1, y1, zbuf + 1, ecol);
        draw_line_2d(x1, y1, x2, y2, zbuf + 1, ecol);
        draw_line_2d(x2, y2, x0, y0, zbuf + 1, ecol);
    }
}

static void sort_tris(SortedTri *arr, int n) {
    for (int gap = n / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < n; i++) {
            SortedTri tmp = arr[i];
            int j = i;
            while (j >= gap && arr[j - gap].depth < tmp.depth) { arr[j] = arr[j - gap]; j -= gap; }
            arr[j] = tmp;
        }
    }
}

static void render_flat_ground(void) {
    float step = (ARENA * 2.0f) / (float)GROUND_CELLS;
    for (int gz = 0; gz < GROUND_CELLS; gz++) {
        float z0 = -ARENA + (float)gz * step, z1 = z0 + step;
        for (int gx = 0; gx < GROUND_CELLS; gx++) {
            float x0 = -ARENA + (float)gx * step, x1 = x0 + step;
            V3 v0 = world_to_view((V3){ x0, 0.0f, z0 }), v1 = world_to_view((V3){ x1, 0.0f, z0 });
            V3 v2 = world_to_view((V3){ x1, 0.0f, z1 }), v3 = world_to_view((V3){ x0, 0.0f, z1 });
            if (v0.z <= NEAR_Z && v1.z <= NEAR_Z && v2.z <= NEAR_Z && v3.z <= NEAR_Z) continue;
            float cx = 0.5f * (x0 + x1) - cam_x, cz = 0.5f * (z0 + z1) - cam_z;
            int chk = ((gx + gz) & 1);
            u64 col = apply_fog_color(chk ? GROUND_R : GROUND_R - 8, chk ? GROUND_G : GROUND_G - 10, chk ? GROUND_B : GROUND_B - 8, sqrtf(cx * cx + cz * cz));
            draw_tri_3d(v0, v1, v2, NEAR_Z, 1, col, 1);
            draw_tri_3d(v0, v2, v3, NEAR_Z, 1, col, 1);
        }
    }
}

static void push_vm_tri(V3 a, V3 b, V3 c, u64 col, unsigned char edges, int *count) {
    if (*count >= MAX_VM_TRI) return;
    SortedTri *st = &g_vm_sorted[(*count)++];
    st->a = a; st->b = b; st->c = c;
    st->depth = (a.z + b.z + c.z) * 0.3333f;
    st->color = col; st->edges = edges;
}

static V3 xform_box_pt(float x, float y, float z, V3 pos, V3 rot) {
    V3 p = { x, y, z };
    V3 r = rot_euler(p, rot.x, rot.y, rot.z);
    r.x += pos.x; r.y += pos.y; r.z += pos.z;
    return r;
}

static void add_box_to_vm(const WeaponBox *bx, V3 pos, V3 rot, int *count) {
    V3 c0 = xform_box_pt(bx->x0, bx->y0, bx->z0, pos, rot);
    V3 c1 = xform_box_pt(bx->x1, bx->y0, bx->z0, pos, rot);
    V3 c2 = xform_box_pt(bx->x1, bx->y1, bx->z0, pos, rot);
    V3 c3 = xform_box_pt(bx->x0, bx->y1, bx->z0, pos, rot);
    V3 c4 = xform_box_pt(bx->x0, bx->y0, bx->z1, pos, rot);
    V3 c5 = xform_box_pt(bx->x1, bx->y0, bx->z1, pos, rot);
    V3 c6 = xform_box_pt(bx->x1, bx->y1, bx->z1, pos, rot);
    V3 c7 = xform_box_pt(bx->x0, bx->y1, bx->z1, pos, rot);
    u64 col = make_rgba(bx->cr, bx->cg, bx->cb, 0x80);
    push_vm_tri(c0, c1, c2, col, 1, count); push_vm_tri(c0, c2, c3, col, 1, count);
    push_vm_tri(c5, c4, c7, col, 1, count); push_vm_tri(c5, c7, c6, col, 1, count);
    push_vm_tri(c4, c0, c3, col, 1, count); push_vm_tri(c4, c3, c7, col, 1, count);
    push_vm_tri(c1, c5, c6, col, 1, count); push_vm_tri(c1, c6, c2, col, 1, count);
    push_vm_tri(c3, c2, c6, col, 1, count); push_vm_tri(c3, c6, c7, col, 1, count);
    push_vm_tri(c4, c5, c1, col, 1, count); push_vm_tri(c4, c1, c0, col, 1, count);
}

static void render_viewmodel_ak47(void) {
    float bob_x = sinf(move_time * 8.0f) * 0.008f * clampf(move_spd / MAX_SPD, 0.0f, 1.0f);
    float bob_y = fabsf(cosf(move_time * 8.0f)) * 0.007f * clampf(move_spd / MAX_SPD, 0.0f, 1.0f);
    V3 vm_pos = { 0.18f + bob_x, -0.17f - bob_y - w_equip * 0.25f, 0.44f - recoil_kick * 0.055f };
    V3 vm_rot = { -recoil_kick * 0.18f, 0.03f, 0.0f };

    if (w_anim == ANIM_RELOAD) {
        float t = sinf((w_time / w_dur) * 3.14159f);
        vm_rot.z += t * 0.55f; vm_rot.x -= t * 0.35f; vm_pos.y -= t * 0.06f;
    } else if (w_anim == ANIM_INSPECT) {
        float t = sinf((w_time / w_dur) * 3.14159f);
        vm_rot.y += t * 0.85f; vm_rot.z -= t * 0.40f;
    }

    int count = 0;
    if (g_ak_loaded && g_ak_ntris > 0) {
        for (int i = 0; i < g_ak_ntris; i++) {
            if (count >= MAX_VM_TRI) break;
            V3 a = rot_euler(g_ak_tris[i].a, vm_rot.x, vm_rot.y, vm_rot.z);
            V3 b = rot_euler(g_ak_tris[i].b, vm_rot.x, vm_rot.y, vm_rot.z);
            V3 c = rot_euler(g_ak_tris[i].c, vm_rot.x, vm_rot.y, vm_rot.z);
            a.x += vm_pos.x; a.y += vm_pos.y; a.z += vm_pos.z;
            b.x += vm_pos.x; b.y += vm_pos.y; b.z += vm_pos.z;
            c.x += vm_pos.x; c.y += vm_pos.y; c.z += vm_pos.z;
            if (a.z <= VM_NEAR_Z && b.z <= VM_NEAR_Z && c.z <= VM_NEAR_Z) continue;
            push_vm_tri(a, b, c, make_rgba(g_ak_tris[i].cr, g_ak_tris[i].cg, g_ak_tris[i].cb, 0x80), 0, &count);
        }
    } else {
        for (int i = 0; i < 5; i++) add_box_to_vm(&g_ak_fallback[i], vm_pos, vm_rot, &count);
    }

    sort_tris(g_vm_sorted, count);
    for (int i = 0; i < count; i++) {
        draw_tri_3d(g_vm_sorted[i].a, g_vm_sorted[i].b, g_vm_sorted[i].c, VM_NEAR_Z, 200, g_vm_sorted[i].color, g_vm_sorted[i].edges);
    }

    if (muzzle_flash > 0.0f) {
        float fx = (float)gs->Width * 0.5f + 85.0f, fy = (float)gs->Height * 0.5f + 42.0f, r = 18.0f * muzzle_flash;
        u64 fcol = make_rgba(255, 220, 90, 0x80);
        gsKit_prim_triangle(gs, fx - r, fy, fx + r, fy, fx, fy - r * 1.4f, 210, fcol);
        gsKit_prim_triangle(gs, fx - r, fy, fx + r, fy, fx, fy + r * 1.4f, 210, fcol);
    }
}

static void reset_enemy(void) {
    g_enemy.x = ENEMY_SPAWN_X; g_enemy.z = ENEMY_SPAWN_Z; g_enemy.yaw = 3.14159f;
    g_enemy.hp = 100; g_enemy.alive = 1; g_enemy.respawn_timer = 0.0f;
    g_enemy.hit_flash = 0.0f; g_enemy.strafe_phase = 0.0f; g_enemy.walk_phase = 0.0f;
}

static void update_enemy(void) {
    if (!g_enemy.alive) {
        g_enemy.respawn_timer -= DT;
        if (g_enemy.respawn_timer <= 0.0f) reset_enemy();
        return;
    }
    if (g_enemy.hit_flash > 0.0f) g_enemy.hit_flash = clampf(g_enemy.hit_flash - DT * 5.0f, 0.0f, 1.0f);
    g_enemy.strafe_phase += DT * 1.6f; g_enemy.walk_phase += DT * 7.0f;
    g_enemy.x = ENEMY_SPAWN_X + sinf(g_enemy.strafe_phase) * 4.5f;
    g_enemy.yaw = atan2f(cam_x - g_enemy.x, cam_z - g_enemy.z);
}

static V3 enemy_pt_view(float lx, float ly, float lz, float cy, float sy) {
    V3 w = { g_enemy.x + lx * cy + lz * sy, ly, g_enemy.z - lx * sy + lz * cy };
    return world_to_view(w);
}

static void push_enemy_quad(V3 a, V3 b, V3 c, V3 d, u64 col) {
    if (g_enemy_nfaces >= MAX_ENEMY_FACES) return;
    WorldFace *wf = &g_enemy_faces[g_enemy_nfaces++];
    wf->v0 = a; wf->v1 = b; wf->v2 = c; wf->v3 = d;
    wf->depth = (a.z + b.z + c.z + d.z) * 0.25f;
    wf->color = col; wf->edges = 1;
}

static void render_enemy(void) {
    if (!g_enemy.alive) return;
    g_enemy_nfaces = 0;
    float cy = cosf(g_enemy.yaw), sy = sinf(g_enemy.yaw);
    float leg_swing = sinf(g_enemy.walk_phase) * 0.14f;

    for (int p = 0; p < 7; p++) {
        const EnemyPart *ep = &g_enemy_parts[p];
        float z_off = (ep->group == 2) ? leg_swing : ((ep->group == 3) ? -leg_swing : 0.0f);
        V3 v0 = enemy_pt_view(ep->x0, ep->y0, ep->z0 + z_off, cy, sy);
        V3 v1 = enemy_pt_view(ep->x1, ep->y0, ep->z0 + z_off, cy, sy);
        V3 v2 = enemy_pt_view(ep->x1, ep->y1, ep->z0 + z_off, cy, sy);
        V3 v3 = enemy_pt_view(ep->x0, ep->y1, ep->z0 + z_off, cy, sy);
        V3 v4 = enemy_pt_view(ep->x0, ep->y0, ep->z1 + z_off, cy, sy);
        V3 v5 = enemy_pt_view(ep->x1, ep->y0, ep->z1 + z_off, cy, sy);
        V3 v6 = enemy_pt_view(ep->x1, ep->y1, ep->z1 + z_off, cy, sy);
        V3 v7 = enemy_pt_view(ep->x0, ep->y1, ep->z1 + z_off, cy, sy);

        unsigned char r = ep->cr, g = ep->cg, b = ep->cb;
        if (g_enemy.hit_flash > 0.0f) {
            r = clamp_u8((int)r + (int)(160.0f * g_enemy.hit_flash));
            g = clamp_u8((int)g - (int)(50.0f * g_enemy.hit_flash));
            b = clamp_u8((int)b - (int)(50.0f * g_enemy.hit_flash));
        }
        u64 col = make_rgba(r, g, b, 0x80);
        push_enemy_quad(v0, v1, v2, v3, col);
        push_enemy_quad(v5, v4, v7, v6, col);
