// Clean-room ATI3DCIF.DLL replacement for running the original ATI MechWarrior 2
// (MW2.DLL SHA-256 c0509cef...a739) under Wine. It implements only the eleven
// entry points MW2.DLL imports, with a small software rasterizer that draws
// into the 16-bit surface the game hands over through state 13. No ATI code,
// headers or SDK text is used: every structure below was derived from the
// MW2.DLL call sites documented in docs/original-capture.md.
//
// Freestanding: no CRT. Only KERNEL32 imports (environment, file output).
using u8 = unsigned char;
using i16 = short;
using u16 = unsigned short;
using u32 = unsigned int;
using i32 = int;
static_assert(sizeof(void*) == 4, "32-bit PE only");

extern "C" {
int _fltused = 0;
__declspec(dllimport) u32 __stdcall GetEnvironmentVariableA(const char*, char*, u32);
__declspec(dllimport) void* __stdcall CreateFileA(const char*, u32, u32, void*, u32, u32, void*);
__declspec(dllimport) i32 __stdcall WriteFile(void*, const void*, u32, u32*, void*);
__declspec(dllimport) void* __stdcall GetModuleHandleA(const char*);
__declspec(dllimport) i32 __stdcall CloseHandle(void*);
__declspec(dllimport) u32 __stdcall GetTickCount();
__declspec(dllimport) i32 __stdcall VirtualProtect(void*, u32, u32, u32*);
}

namespace {

// ---- Observed MW2.DLL contract --------------------------------------------
// Vertex (40 bytes, VTCF): x, y, z, s, t, w, r, g, b, a. x/y are screen pixels,
// s/t are texture coordinates normalised to [0,1] and pre-multiplied by w when
// perspective correction is requested; r/g/b/a are 0..255 floats.
struct Vertex { float x, y, z, s, t, w, r, g, b, a; };
static_assert(sizeof(Vertex) == 40);

// Texture map descriptor passed to TextureReg (0x44 bytes, built at 0x100640e0).
struct TexMap {
    u32 size;        // 0x44
    u32 mipmapped;   // 0/1
    void* levels[11];
    u32 log2_width, log2_height;
    u32 format;      // 3 = 16-bit 1:5:5:5
    u32 chroma_key;  // packed r | g<<8 | b<<16
};
static_assert(sizeof(TexMap) == 0x44);

enum State : u32 {
    kVertexType = 1, kPrimType = 2, kSolidColor = 3, kShadeMode = 4,
    kTexEnable = 5, kTexSelect = 6, kTexLight = 7, kPerspective = 8,
    kTexFilter = 9, kTexOp = 10, kAlphaSrc = 11, kAlphaDst = 12,
    kDrawPtr = 13, kDrawPitch = 14, kDrawFormat = 15, kViewport = 16,
    kStateCount = 32
};
enum Prim : u32 { kLine = 0, kTri = 1, kQuad = 2, kRect = 3, kPoint = 4 };

// Textures inside DirectDraw surfaces hold 5:6:5 once the compat layer has unlocked them
// (compat.cpp, the 5:5:5 view of Wine's 5:6:5 surfaces); the Rage kept the CIF format.
struct Texture { bool used; TexMap map; bool rgb565[11]; };  // Per level: in a converted surface.
constexpr u32 kMaxTextures = 1024;
Texture g_textures[kMaxTextures];

struct Context {
    u32 state[kStateCount];
    i32 clip_top, clip_left, clip_bottom, clip_right;
};
Context g_context;
bool g_context_live = false;
bool g_initialised = false;

// ---- Diagnostics ------------------------------------------------------------
void* g_log = nullptr;
char g_dump_dir[260];
void* g_prims = nullptr;  // MW2_CIF_PRIMS, see log_primitives
u32 g_prims_frame = 0;
u32 g_dump_every = 0;
u32 g_dump_first = 0;
u32 g_frame = 0;
u32 g_frame_tris = 0, g_frame_lines = 0, g_frame_calls = 0;
u32 g_total_tris = 0;
void* g_probe = nullptr;      // MW2_CIF_PROBE: per-frame mover state from MW2.DLL's memory.
u32 g_probe_every = 10;       // MW2_CIF_PROBE_EVERY frames.
u32 g_probe_gt[64];           // MW2_CIF_PROBE_GT: ground target indices whose records the probe logs.
u32 g_probe_gt_count = 0;
i32 g_probe_nodes[3];         // MW2_CIF_PROBE_NODES "x,z,r": ray-list nodes centred near (x, z).
bool g_probe_nodes_on = false;
i32 g_probe_owner = -1;        // MW2_CIF_PROBE_OWNER: the mover whose projectiles proj= lists (default the player).

u32 length(const char* s) { u32 n = 0; while (s[n]) ++n; return n; }
void append(char* out, u32& n, u32 cap, const char* s) { while (*s && n + 1 < cap) out[n++] = *s++; out[n] = 0; }
void append_u(char* out, u32& n, u32 cap, u32 v, u32 base = 10, u32 width = 0) {
    char tmp[16]; u32 k = 0;
    do { u32 d = v % base; tmp[k++] = static_cast<char>(d < 10 ? '0' + d : 'a' + d - 10); v /= base; } while (v);
    while (k < width && k < sizeof tmp) tmp[k++] = '0';
    while (k && n + 1 < cap) out[n++] = tmp[--k];
    out[n] = 0;
}
void log_line(const char* text) {
    if (!g_log) return;
    u32 written = 0;
    WriteFile(g_log, text, length(text), &written, nullptr);
    WriteFile(g_log, "\n", 1, &written, nullptr);
}

void read_environment() {
    char path[260];
    if (GetEnvironmentVariableA("MW2_CIF_LOG", path, sizeof path) - 1 < sizeof path - 1) {
        g_log = CreateFileA(path, 0x40000000u /*GENERIC_WRITE*/, 1, nullptr, 2 /*CREATE_ALWAYS*/, 0x80, nullptr);
        if (g_log == reinterpret_cast<void*>(-1)) g_log = nullptr;
    }
    if (GetEnvironmentVariableA("MW2_CIF_DUMP", g_dump_dir, sizeof g_dump_dir) - 1 >= sizeof g_dump_dir - 1)
        g_dump_dir[0] = 0;
    char number[32];
    auto parse = [](const char* s) { u32 v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + static_cast<u32>(*s++ - '0'); return v; };
    if (GetEnvironmentVariableA("MW2_CIF_DUMP_EVERY", number, sizeof number) - 1 < sizeof number - 1)
        g_dump_every = parse(number);
    if (GetEnvironmentVariableA("MW2_CIF_DUMP_FIRST", number, sizeof number) - 1 < sizeof number - 1)
        g_dump_first = parse(number);
    if (g_dump_dir[0] && g_dump_every == 0) g_dump_every = 30;
    if (GetEnvironmentVariableA("MW2_CIF_PROBE", path, sizeof path) - 1 < sizeof path - 1) {
        g_probe = CreateFileA(path, 0x40000000u, 1, nullptr, 2, 0x80, nullptr);
        if (g_probe == reinterpret_cast<void*>(-1)) g_probe = nullptr;
    }
    if (GetEnvironmentVariableA("MW2_CIF_PROBE_EVERY", number, sizeof number) - 1 < sizeof number - 1)
        g_probe_every = parse(number);
    if (g_probe_every == 0) g_probe_every = 1;
    if (GetEnvironmentVariableA("MW2_CIF_PROBE_NODES", path, sizeof path) - 1 < sizeof path - 1) {
        u32 k = 0;
        for (const char* s = path; *s && k < 3;) {
            bool negative = false;
            while (*s && (*s < '0' || *s > '9')) negative = *s++ == '-';
            if (!*s) break;
            const i32 v = static_cast<i32>(parse(s));
            g_probe_nodes[k++] = negative ? -v : v;
            while (*s >= '0' && *s <= '9') ++s;
        }
        g_probe_nodes_on = k == 3;
    }
    if (GetEnvironmentVariableA("MW2_CIF_PROBE_GT", path, sizeof path) - 1 < sizeof path - 1) {
        for (const char* s = path; *s && g_probe_gt_count < 64;) { // "0,1,2,...": indices.
            if (*s < '0' || *s > '9') { ++s; continue; }
            g_probe_gt[g_probe_gt_count++] = parse(s);
            while (*s >= '0' && *s <= '9') ++s;
        }
    }
    if (GetEnvironmentVariableA("MW2_CIF_PROBE_OWNER", number, sizeof number) - 1 < sizeof number - 1)
        g_probe_owner = static_cast<i32>(parse(number));
    if (GetEnvironmentVariableA("MW2_CIF_PRIMS", path, sizeof path) - 1 < sizeof path - 1) {
        g_prims = CreateFileA(path, 0x40000000u, 1, nullptr, 2, 0x80, nullptr);
        if (g_prims == reinterpret_cast<void*>(-1)) g_prims = nullptr;
    }
    if (GetEnvironmentVariableA("MW2_CIF_PRIMS_FRAME", number, sizeof number) - 1 < sizeof number - 1)
        g_prims_frame = parse(number);
}

// ---- Mover state probe --------------------------------------------------------
// Reads MW2.DLL's globals at their Ghidra addresses (image base 0x10000000) relocated to
// the loaded module. Diagnostics only; nothing is written to the game's memory.
void append_i(char* out, u32& n, u32 cap, i32 v) {
    if (v < 0) { append(out, n, cap, "-"); v = -v; }
    append_u(out, n, cap, static_cast<u32>(v));
}
bool g_probe_navs_written = false;
void probe_navs(const u8* base) {
    // The nav table once: DAT_10117ef0 (0x54 each, DAT_10180c28 of them), index:x,z/flags/radius.
    const auto at = [&](u32 va) { return base + (va - 0x10000000u); };
    char line[4096]; u32 n = 0;
    append(line, n, sizeof line, "probe navs");
    const i32 navs = *reinterpret_cast<const i32*>(at(0x10180c28));
    for (i32 k = 0; k < navs && k < 128; ++k) {
        const u8* nav = at(0x10117ef0 + static_cast<u32>(k) * 0x54);
        append(line, n, sizeof line, " ");
        append_i(line, n, sizeof line, k);
        append(line, n, sizeof line, ":");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(nav + 0x18)));
        append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(nav + 0x20)));
        append(line, n, sizeof line, "/");
        append_u(line, n, sizeof line, *reinterpret_cast<const u16*>(nav + 0x24), 16);
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(nav + 0x10)));
    }
    u32 written = 0;
    WriteFile(g_probe, line, n, &written, nullptr);
    WriteFile(g_probe, "\n", 1, &written, nullptr);
}

// The palette state whenever it changes: the current slot DAT_10182764, the fade's flag
// DAT_10182768, target slot DAT_10182770 and frames left DAT_10182780, the PALG ids
// DAT_100e4d10[0..19], and FUN_10063d50's float table DAT_10086880 at a few indices (the
// colours FUN_10026f90 gives flat faces).
i32 g_probe_pal_last[8] = {-99, -99, -99, -99, -99, -99, -99, -99};
void probe_palette(const u8* base) {
    const auto at = [&](u32 va) { return base + (va - 0x10000000u); };
    const auto rd32 = [&](u32 va) { return *reinterpret_cast<const i32*>(at(va)); };
    const auto rdf = [&](u32 va) { return static_cast<i32>(*reinterpret_cast<const float*>(at(va))); };
    static constexpr u32 kIndices[] = {0, 4, 32, 48, 0xe0, 0xef};
    const i32 now[8] = {rd32(0x10182764), rd32(0x10182768), rd32(0x10182770), rd32(0x10182780) > 0,
                        rdf(0x10086880 + 4 * 12), rdf(0x10086880 + 4 * 12 + 4), rdf(0x10086880 + 4 * 12 + 8), 0};
    bool same = true;
    for (u32 k = 0; k < 8; ++k) same = same && now[k] == g_probe_pal_last[k];
    if (same) return;
    for (u32 k = 0; k < 8; ++k) g_probe_pal_last[k] = now[k];
    char line[1024]; u32 n = 0;
    append(line, n, sizeof line, "probe pal frame=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, rd32(0x1017ef94));
    append(line, n, sizeof line, " slot=");
    append_i(line, n, sizeof line, now[0]);
    append(line, n, sizeof line, " fade=");
    append_i(line, n, sizeof line, now[1]);
    append(line, n, sizeof line, " target=");
    append_i(line, n, sizeof line, now[2]);
    append(line, n, sizeof line, " left=");
    append_i(line, n, sizeof line, rd32(0x10182780));
    append(line, n, sizeof line, " ids=");
    for (u32 k = 0; k < 20; ++k) {
        if (k) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, rd32(0x100e4d10 + 4 * k));
    }
    for (const u32 i : kIndices) {
        append(line, n, sizeof line, " f");
        append_u(line, n, sizeof line, i);
        append(line, n, sizeof line, "=");
        for (u32 c = 0; c < 3; ++c) {
            if (c) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, rdf(0x10086880 + i * 12 + c * 4));
        }
    }
    u32 written = 0;
    WriteFile(g_probe, line, n, &written, nullptr);
    WriteFile(g_probe, "\n", 1, &written, nullptr);
}

void probe_frame() {
    if (!g_probe || g_frame % g_probe_every != 0) return;
    if (!g_probe_navs_written) {
        if (const u8* base = static_cast<const u8*>(GetModuleHandleA("MW2.DLL"))) probe_navs(base);
        g_probe_navs_written = true;
    }
    if (const u8* base = static_cast<const u8*>(GetModuleHandleA("MW2.DLL"))) probe_palette(base);
    const u8* base = static_cast<const u8*>(GetModuleHandleA("MW2.DLL"));
    if (!base) return;
    const auto at = [&](u32 va) { return base + (va - 0x10000000u); };
    const auto rd32 = [&](const u8* p) { return *reinterpret_cast<const i32*>(p); };
    const auto rd16 = [&](const u8* p) { return *reinterpret_cast<const u16*>(p); };
    const auto rdf = [&](const u8* p) { return *reinterpret_cast<const float*>(p); };
    char line[8192]; u32 n = 0;
    append(line, n, sizeof line, "probe frame=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, rd32(at(0x1017ef94)));            // DAT_1017ef94
    append(line, n, sizeof line, " player=");
    append_i(line, n, sizeof line, rd32(at(0x1017f0a8)));            // DAT_1017f0a8
    append(line, n, sizeof line, " hits_taken=");
    append_u(line, n, sizeof line, rd16(at(0x10177e80 + 0x1b)));     // mission stats +0x1b
    {   // FUN_10029b30's LOD scale: the camera's +0xa0 (PTR_DAT_101824dc), x1000.
        const u8* camera = reinterpret_cast<const u8*>(rd32(at(0x101824dc)));
        append(line, n, sizeof line, " lods=");
        append_i(line, n, sizeof line, camera ? static_cast<i32>(rdf(camera + 0xa0) * 1000.0f) : -1);
    }
    append(line, n, sizeof line, " rng=");
    append_u(line, n, sizeof line, static_cast<u32>(rd32(at(0x1018dc14))));  // FUN_1003b6f0 ring cursor
    const i32 count = rd32(at(0x101807f0));                          // DAT_101807f0
    for (i32 i = 0; i < count && i < 24; ++i) {
        const u8* rec = reinterpret_cast<const u8*>(rd32(at(0x10113e50 + static_cast<u32>(i) * 4)));
        if (!rec) continue;
        const u8* physics = reinterpret_cast<const u8*>(rd32(rec + 0x20));
        const u8* controls = reinterpret_cast<const u8*>(rd32(rec + 0x4c));
        append(line, n, sizeof line, " |");
        append_i(line, n, sizeof line, i);
        append(line, n, sizeof line, ":t");
        append_i(line, n, sizeof line, rd32(rec + 0x08));
        append(line, n, sizeof line, " k");
        append_i(line, n, sizeof line, rd32(rec + 0x00));
        append(line, n, sizeof line, " f");
        append_u(line, n, sizeof line, rd16(rec + 0x14), 16);
        append(line, n, sizeof line, " s");
        append_i(line, n, sizeof line, static_cast<i16>(rd16(rec + 0x14a)));
        append(line, n, sizeof line, " tg");
        append_u(line, n, sizeof line, rd16(rec + 0x14e), 16);
        append(line, n, sizeof line, " mv");
        append_i(line, n, sizeof line, static_cast<i16>(rd16(rec + 0x170)));
        append(line, n, sizeof line, " pw");
        append_i(line, n, sizeof line, physics ? rd32(physics + 0xa0) : -99);
        append(line, n, sizeof line, " ht");
        append_i(line, n, sizeof line, physics ? static_cast<i32>(rdf(physics + 0x98)) : -99);
        append(line, n, sizeof line, " p");
        append_i(line, n, sizeof line, static_cast<i32>(rdf(rec + 0x50)));
        append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(rdf(rec + 0x54)));
        append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(rdf(rec + 0x58)));
        append(line, n, sizeof line, " h");
        append_i(line, n, sizeof line, static_cast<i32>(rdf(rec + 0x60)));
        // The heading in hundredths of a degree and the leg yaw rate response (target +0x38,
        // current +0x3c, degrees a second, hundredths), which FUN_100196a0 integrates.
        append(line, n, sizeof line, " hd");
        append_i(line, n, sizeof line, static_cast<i32>(rdf(rec + 0x60) * 100.0f));
        append(line, n, sizeof line, " yr");
        append_i(line, n, sizeof line, physics ? static_cast<i32>(rdf(physics + 0x38) * 100.0f) : -9999);
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, physics ? static_cast<i32>(rdf(physics + 0x3c) * 100.0f) : -9999);
        // Torso azimuth +0x0c and its target +0x08, elevation +0x1c (FUN_100196a0's responses),
        // and the control record's pan +0x04. Tenths of a degree.
        append(line, n, sizeof line, " tw");
        append_i(line, n, sizeof line, physics ? static_cast<i32>(rdf(physics + 0x0c) * 10.0f) : -9999);
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, physics ? static_cast<i32>(rdf(physics + 0x08) * 10.0f) : -9999);
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, controls ? static_cast<i32>(rdf(controls + 0x04) * 10.0f) : -9999);
        append(line, n, sizeof line, "/"); // The ramp's last tick +0x04 and duration +0x10.
        append_i(line, n, sizeof line, physics ? rd32(physics + 0x04) : -9999);
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, physics ? static_cast<i32>(rdf(physics + 0x10) * 10.0f) : -9999);
        append(line, n, sizeof line, " el");
        append_i(line, n, sizeof line, physics ? static_cast<i32>(rdf(physics + 0x1c) * 10.0f) : -9999);
        append(line, n, sizeof line, " th");
        append_i(line, n, sizeof line, controls ? static_cast<i32>(rdf(controls + 0x08) * 10000.0f) : -99);
        append(line, n, sizeof line, " rd");
        append_i(line, n, sizeof line, controls ? static_cast<i32>(rdf(controls + 0x0c)) : -99);
        append(line, n, sizeof line, " g78="); // Mover record +0x78 (the slope term's guard).
        append_i(line, n, sizeof line, rd32(rec + 0x78));
        append(line, n, sizeof line, " o80=0x"); // Object +0x80 movement flags.
        append_u(line, n, sizeof line, physics ? static_cast<u32>(rd32(physics + 0x80)) : 0, 16);
        append(line, n, sizeof line, " csb="); // Object +0x2c scalar speed, raw float bits.
        append_u(line, n, sizeof line, physics ? static_cast<u32>(rd32(physics + 0x2c)) : 0xffffffffu, 16);
        // AI flags +0x152, hostile +0x154, leader event +0x144 and the state counts of the
        // three AIT tables at +0x11c..+0x124 (FUN_10014220), 0 for an empty slot.
        // The AI's target metrics (FUN_1001d840): horizontal +0xc0 for the target +0xdc, and the
        // state target +0x14c the state handlers pass (0x10012256).
        append(line, n, sizeof line, " hz=");
        append_i(line, n, sizeof line, static_cast<i32>(rdf(rec + 0xc0)));
        append(line, n, sizeof line, "/");
        append_u(line, n, sizeof line, static_cast<u32>(rd32(rec + 0xdc)) & 0xffffu, 16);
        append(line, n, sizeof line, "/");
        append_u(line, n, sizeof line, rd16(rec + 0x14c), 16);
        // FUN_100210d0's contact: the physics object's counter +0xa4 and the mover it met (+0x7c).
        if (physics) {
            append(line, n, sizeof line, " ct=");
            append_i(line, n, sizeof line, rd32(physics + 0xa4));
            append(line, n, sizeof line, "/");
            append_i(line, n, sizeof line, rd32(rec + 0x7c));
        }
        append(line, n, sizeof line, " ai=");
        append_i(line, n, sizeof line, rd32(rec + 0x10)); // Controller: 2 AI (FUN_100121b0 returns for 1).
        append(line, n, sizeof line, ":");
        append_u(line, n, sizeof line, rd16(rec + 0x152), 16);
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, rd32(rec + 0x154));
        append(line, n, sizeof line, "/");
        append_u(line, n, sizeof line, rd16(rec + 0x144), 16);
        for (u32 k = 0; k < 3; ++k) {
            const u8* table = reinterpret_cast<const u8*>(rd32(rec + 0x11c + k * 4));
            append(line, n, sizeof line, k ? "." : "/");
            append_u(line, n, sizeof line, table ? rd16(table) : 0u);
        }
        // FUN_10020b50's view of the weapons: per record of the physics object's table
        // (+0x54, count +0xa8, 0x68 apart) the state +0x08 (-1 dead) and rounds +0x20.
        if (physics) {
            append(line, n, sizeof line, " wn=");
            const i32 weapons = rd32(physics + 0xa8);
            append_i(line, n, sizeof line, weapons);
            const u8* records = reinterpret_cast<const u8*>(rd32(physics + 0x54));
            for (i32 w = 0; records && w < weapons && w < 10; ++w) {
                const u8* r = records + static_cast<u32>(w) * 0x68;
                append(line, n, sizeof line, w ? "," : ":");
                append_i(line, n, sizeof line, rd32(r + 0x08));
                append(line, n, sizeof line, "/");
                append_i(line, n, sizeof line, rd32(r + 0x20));
            }
        }
    }
    // Claimed navpoints: DAT_10117ef0, stride 0x54, count DAT_10180c28; owner +0x08, flags
    // +0x24 (bit 1 claimed), position +0x18.., radius +0x10 (FUN_1001cde0).
    {
        const i32 navs = rd32(at(0x10180c28));
        for (i32 k = 0; k < navs && k < 128; ++k) {
            const u8* nav = at(0x10117ef0 + static_cast<u32>(k) * 0x54);
            if ((rd16(nav + 0x24) & 1) == 0) continue;
            append(line, n, sizeof line, " nav");
            append_i(line, n, sizeof line, k);
            append(line, n, sizeof line, ":o");
            append_u(line, n, sizeof line, static_cast<u32>(rd32(nav + 0x08)), 16);
            append(line, n, sizeof line, " f");
            append_u(line, n, sizeof line, rd16(nav + 0x24), 16);
            append(line, n, sizeof line, " p");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(nav + 0x18)));
            append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(nav + 0x1c)));
            append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(nav + 0x20)));
            append(line, n, sizeof line, " r");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(nav + 0x10)));
        }
    }
    // The player's weapon records live on the mover's object (+0x20): records +0x54 (0x68
    // each), count +0xa8, selection +0xac (FUN_10040ff0); each record: kind +0, catalog +4,
    // state +8, group +0xc.
    const i32 player = rd32(at(0x1017f0a8));
    const u8* pmover = player >= 0 && player < count
        ? reinterpret_cast<const u8*>(rd32(at(0x10113e50 + static_cast<u32>(player) * 4))) : nullptr;
    const u8* prec = pmover ? reinterpret_cast<const u8*>(rd32(pmover + 0x20)) : nullptr;
    if (prec) {
        // FUN_10042060's convergence: range ramp current +0xa0, reticle hit distance +0xb0,
        // and the reticle pick DAT_1018e95c (a ray-list node; its +0x00 word and flags +0x02).
        append(line, n, sizeof line, " conv=");
        append_i(line, n, sizeof line, rd32(pmover + 0xa0));
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, rd32(pmover + 0xb0));
        const u8* pick = reinterpret_cast<const u8*>(rd32(at(0x1018e95c)));
        append(line, n, sizeof line, " pick=0x");
        append_u(line, n, sizeof line, pick ? static_cast<u32>(rd16(pick)) | static_cast<u32>(rd16(pick + 2)) << 16 : 0u, 16);
        // The shot node (mover +0x48, FUN_100422a0) and the player's live projectiles: the
        // pool DAT_100875b0..DAT_1008ac5c, 0x50 a record (FUN_10041510): active +0x38, owner
        // +0x40, velocity +0x08.., object +0x2c whose node position is +0x60.. (FUN_1000fe80).
        if (const u8* node = reinterpret_cast<const u8*>(rd32(pmover + 0x48))) {
            append(line, n, sizeof line, " shotnode=");
            for (u32 k = 0; k < 3; ++k) {
                if (k) append(line, n, sizeof line, ",");
                append_i(line, n, sizeof line, static_cast<i32>(rdf(node + 0x60 + k * 4)));
            }
        }
        {
            int shown = 0;
            for (u32 a = 0x100875b0; a <= 0x1008ac5f && shown < 8; a += 0x50) {
                const u8* pr = at(a);
                if (rd32(pr + 0x38) != 1 || rd32(pr + 0x40) != (g_probe_owner >= 0 ? g_probe_owner : player)) continue;
                const u8* obj = reinterpret_cast<const u8*>(rd32(pr + 0x2c));
                if (!obj) continue;
                append(line, n, sizeof line, shown ? ";" : " proj=");
                for (u32 k = 0; k < 3; ++k) {
                    if (k) append(line, n, sizeof line, ",");
                    append_i(line, n, sizeof line, static_cast<i32>(rdf(obj + 0x60 + k * 4)));
                }
                append(line, n, sizeof line, "@");
                for (u32 k = 0; k < 3; ++k) {
                    if (k) append(line, n, sizeof line, ",");
                    append_i(line, n, sizeof line, static_cast<i32>(rdf(pr + 0x08 + k * 4)));
                }
                ++shown;
            }
        }
        // The player's target code (mover +0xdc: index | category << 8, 0x1000 = none).
        append(line, n, sizeof line, " tgt=0x");
        const u32 target = static_cast<u32>(rd32(pmover + 0xdc));
        append_u(line, n, sizeof line, target, 16);
        if ((target & 0xf00) == 0x100 && static_cast<i32>(target & 0xff) < rd32(at(0x10180c28))) {
            const u8* nav = at(0x10117ef0 + (target & 0xff) * 0x54); // The nav it heads for.
            append(line, n, sizeof line, " tnav=");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(nav + 0x18)));
            append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(nav + 0x20)));
        }
        // Contact counter +0xa4, velocity +0xf4.. and proposed velocity +0x100.. (x1000).
        append(line, n, sizeof line, " phys a4=");
        append_i(line, n, sizeof line, rd32(prec + 0xa4));
        append(line, n, sizeof line, " v=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(prec + 0xf4 + k * 4) * 1000.0f));
        }
        append(line, n, sizeof line, " pv=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(prec + 0x100 + k * 4) * 1000.0f));
        }
        // Zone records (object +0x58 -> eight 0x28-byte zones: front, rear and structure as floats).
        const u8* zones = reinterpret_cast<const u8*>(rd32(prec + 0x58));
        if (zones) {
            append(line, n, sizeof line, " zn");
            for (u32 z = 0; z < 8; ++z) {
                const u8* zr = zones + z * 0x28;
                append(line, n, sizeof line, " ");
                append_i(line, n, sizeof line, static_cast<i32>(rdf(zr + 0)));
                append(line, n, sizeof line, "/");
                append_i(line, n, sizeof line, static_cast<i32>(rdf(zr + 4)));
                append(line, n, sizeof line, "/");
                append_i(line, n, sizeof line, static_cast<i32>(rdf(zr + 8)));
            }
        }
        const u8* records = reinterpret_cast<const u8*>(rd32(prec + 0x54));
        const i32 slots = rd32(prec + 0xa8);
        append(line, n, sizeof line, " wp sel=");
        append_i(line, n, sizeof line, rd32(prec + 0xac));
        for (i32 w = 0; records && w < slots && w < 10; ++w) {
            const u8* r = records + static_cast<u32>(w) * 0x68;
            append(line, n, sizeof line, " ");
            append_i(line, n, sizeof line, rd32(r + 0x04));
            append(line, n, sizeof line, "/");
            append_i(line, n, sizeof line, rd32(r + 0x08));
            append(line, n, sizeof line, "/");
            append_i(line, n, sizeof line, rd32(r + 0x0c));
            append(line, n, sizeof line, "/");
            append_i(line, n, sizeof line, rd32(r + 0x00));
        }
    }
    // Mission end: DAT_10184848 (0x1000b32e, the player team's result has been shown),
    // DAT_1017f5ac (the icanthackit override), DAT_1017f098 (SimMain's exit, FUN_100360a0),
    // DAT_101839cc (a cockpit message is playing) and the player team's +0x38 status in the
    // team records at 0x1013bdd0 (0x3c0a each; team index DAT_101807f8).
    append(line, n, sizeof line, " shots=");
    append_u(line, n, sizeof line, rd16(at(0x10177e80 + 0x13)));
    append(line, n, sizeof line, " over=");
    append_i(line, n, sizeof line, rd32(at(0x10184848)));
    append(line, n, sizeof line, " succ=");
    append_i(line, n, sizeof line, rd32(at(0x1017f5ac)));
    append(line, n, sizeof line, " exitf=");
    append_i(line, n, sizeof line, rd32(at(0x1017f098)));
    append(line, n, sizeof line, " msg=");
    append_i(line, n, sizeof line, rd32(at(0x101839cc)) != 0);
    const i32 team = rd32(at(0x101807f8));
    append(line, n, sizeof line, " team=");
    append_i(line, n, sizeof line, team);
    // The shared face normal DAT_1017f788 (written by every box ray, box height and terrain face
    // query) and the selected ground normal DAT_1017f794 (FUN_100105e0), times 1000.
    // The light FUN_1002b370 used this frame (DAT_10092f44..4c, copied from the camera's +0x1c
    // by FUN_1002e640) and the camera's own vector at 0x10182454, which a LITO object's position
    // has replaced by now (0x100048db), both times 1000; then the directional flag and ambient.
    append(line, n, sizeof line, " lt=");
    for (u32 k = 0; k < 3; ++k) {
        if (k) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(at(0x10092f44 + 4 * k)) * 1000.0f));
    }
    append(line, n, sizeof line, " cl=");
    for (u32 k = 0; k < 3; ++k) {
        if (k) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(at(0x10182454 + 4 * k)) * 1000.0f));
    }
    append(line, n, sizeof line, " lf=");
    append_i(line, n, sizeof line, rd32(at(0x100e4e48)));
    append(line, n, sizeof line, "/");
    append_i(line, n, sizeof line, rd32(at(0x100e4ea0)));
    append(line, n, sizeof line, " scr=");
    for (u32 k = 0; k < 3; ++k) {
        if (k) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(at(0x1017f788 + 4 * k)) * 1000.0f));
    }
    append(line, n, sizeof line, " gsel=");
    for (u32 k = 0; k < 3; ++k) {
        if (k) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(at(0x1017f794 + 4 * k)) * 1000.0f));
    }
    append(line, n, sizeof line, " tal="); // Team table 0x10113ab4 (0x38 each): +0x0c alliance (FUN_10019400).
    for (u32 k = 0; k < 8; ++k) {
        if (k) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, rd32(at(0x10113ac0 + k * 0x38)));
    }
    append(line, n, sizeof line, " st=");
    append_i(line, n, sizeof line, team >= 0 && team < 8 ? *at(0x1013bdd0 + static_cast<u32>(team) * 0x3c0a + 0x38) : -1);
    // FUN_1000b1e0's order runtime: per team (DAT_1013bdc0 of them, 0x3c0a from 0x1013bdd0)
    // the current order DAT_1013bcc0[team], then each order's status byte (+0x3a, 0x13f apart)
    // as one hex digit: 5 succeeded, 6 failed, 7 bound, 3 inactive.
    append(line, n, sizeof line, " ord=");
    const i32 teams = rd32(at(0x1013bdc0));
    for (i32 t = 0; t < teams && t < 8; ++t) {
        const u32 record = 0x1013bdd0 + static_cast<u32>(t) * 0x3c0a;
        if (t) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, rd32(at(0x1013bcc0 + static_cast<u32>(t) * 4)));
        append(line, n, sizeof line, ":");
        const i32 orders = rd32(at(record));
        for (i32 k = 0; k < orders && k < 48; ++k) {
            const u8 status = *at(record + 0x3a + static_cast<u32>(k) * 0x13f);
            const char digit[2] = {status < 16 ? "0123456789abcdef"[status] : 'x', 0};
            append(line, n, sizeof line, digit);
        }
    }
    // Ground target records (DAT_10113f40, 0x40 each; FUN_1000a280, FUN_10044350): index,
    // integer hit points +0x08 and flags +0x00 (bits 0xe: destroyed).
    if (g_probe_gt_count) append(line, n, sizeof line, " gt=");
    for (u32 k = 0; k < g_probe_gt_count; ++k) {
        const u8* gt = at(0x10113f40 + g_probe_gt[k] * 0x40);
        if (k) append(line, n, sizeof line, ",");
        append_u(line, n, sizeof line, g_probe_gt[k]);
        append(line, n, sizeof line, ":");
        append_i(line, n, sizeof line, rd32(gt + 0x08));
        append(line, n, sizeof line, "/");
        append_u(line, n, sizeof line, rd16(gt), 16);
    }
    // gtpos=: each probed GT's intact chunk (+0x04, records DAT_100f2340 0x7c apart) and its
    // node (+0x20), whose world position is +0x60.. (FUN_1000fe80).
    if (g_probe_gt_count) append(line, n, sizeof line, " gtpos=");
    for (u32 k = 0; k < g_probe_gt_count; ++k) {
        const u8* gt = at(0x10113f40 + g_probe_gt[k] * 0x40);
        const i32 chunk = rd32(gt + 0x04);
        const u8* node = chunk >= 0 && chunk < 0x402
            ? reinterpret_cast<const u8*>(rd32(at(0x100f2340 + static_cast<u32>(chunk) * 0x7c + 0x20))) : nullptr;
        if (k) append(line, n, sizeof line, ";");
        append_u(line, n, sizeof line, g_probe_gt[k]);
        append(line, n, sizeof line, ":");
        for (u32 c = 0; c < 3; ++c) {
            if (c) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, node ? static_cast<i32>(rdf(node + 0x60 + c * 4)) : 0);
        }
        // The chunk's ray-list node (+0x1c, FUN_10025950): its world centre +0x34.. and type
        // +0x24, which FUN_10025970 returns before the node position; "@-" when there is none.
        const u8* ray = chunk >= 0 && chunk < 0x402
            ? reinterpret_cast<const u8*>(rd32(at(0x100f2340 + static_cast<u32>(chunk) * 0x7c + 0x1c))) : nullptr;
        append(line, n, sizeof line, ray ? "@" : "@-");
        for (u32 c = 0; ray && c < 3; ++c) {
            if (c) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(ray + 0x34 + c * 4)));
        }
        if (ray) {
            append(line, n, sizeof line, "t");
            append_i(line, n, sizeof line, rd16(ray + 0x24));
        }
        // The ray node's current WTB (+0x20, FUN_10029b30's pick from the chain at +0x1c, next
        // at +0x0c; 0x1000df20's polygon ray reads it): L, its index in the chain and the chain
        // length, L- when none, L? when not on the chain.
        if (ray) {
            const u8* head = reinterpret_cast<const u8*>(rd32(ray + 0x1c));
            const u8* cur = reinterpret_cast<const u8*>(rd32(ray + 0x20));
            append(line, n, sizeof line, "L");
            i32 index = -1, levels = 0;
            for (const u8* w = head; w && levels < 16; w = reinterpret_cast<const u8*>(rd32(w + 0x0c)), ++levels)
                if (w == cur) index = levels;
            if (!cur) append(line, n, sizeof line, "-");
            else if (index < 0) append(line, n, sizeof line, "?");
            else append_i(line, n, sizeof line, index);
            append(line, n, sizeof line, "/");
            append_i(line, n, sizeof line, levels);
            // The current level's first vertex record (0x50 apart from +0x18): +0x00.. and the
            // +0x0c.. position 0x1000df20's polygon test reads, and its first face's +0x14 normal.
            if (cur) {
                const u8* v0 = cur + 0x18;
                append(line, n, sizeof line, "v");
                for (u32 c = 0; c < 6; ++c) {
                    append(line, n, sizeof line, c ? "," : "");
                    append_i(line, n, sizeof line, static_cast<i32>(rdf(v0 + c * 4)));
                }
                const u8* f0 = cur + rd32(cur + 0x08);
                append(line, n, sizeof line, "n");
                for (u32 c = 0; c < 3; ++c) {
                    append(line, n, sizeof line, c ? "," : "");
                    append_i(line, n, sizeof line, static_cast<i32>(rdf(f0 + 0x14 + c * 4) * 100.0f));
                }
            }
        }
    }
    // The ray list FUN_10010940 / FUN_10010a90 walk: DAT_1017f6a0 points at a sentinel whose
    // +0x10 is the first node, each node's +0x10 the next. Nodes centred (+0x34..+0x3c) within
    // r of (x, z): type +0x24, flags +0x02, radius +0x40.
    if (g_probe_nodes_on) {
        append(line, n, sizeof line, " nodes=");
        const u8* sentinel = reinterpret_cast<const u8*>(rd32(at(0x1017f6a0)));
        const u8* node = sentinel ? reinterpret_cast<const u8*>(rd32(sentinel + 0x10)) : nullptr;
        for (u32 guard = 0; node && guard < 50000; ++guard, node = reinterpret_cast<const u8*>(rd32(node + 0x10))) {
            const float dx = rdf(node + 0x34) - static_cast<float>(g_probe_nodes[0]);
            const float dz = rdf(node + 0x3c) - static_cast<float>(g_probe_nodes[1]);
            const float r = static_cast<float>(g_probe_nodes[2]);
            if (dx * dx + dz * dz > r * r) continue;
            append_i(line, n, sizeof line, rd32(node + 0x24));
            append(line, n, sizeof line, "/");
            append_u(line, n, sizeof line, rd16(node + 0x02), 16);
            append(line, n, sizeof line, "@");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(node + 0x34)));
            append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(node + 0x38)));
            append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(node + 0x3c)));
            append(line, n, sizeof line, "/");
            append_i(line, n, sizeof line, static_cast<i32>(rdf(node + 0x40)));
            // Kinds 2/7: the current level (+0x20 in the +0x1c chain) and whether its first
            // vertex's +0x0c is transformed (w) or still the local +0x00 (l).
            const i32 kind = rd32(node + 0x24);
            if (kind == 2 || kind == 7) {
                const u8* head = reinterpret_cast<const u8*>(rd32(node + 0x1c));
                const u8* cur = reinterpret_cast<const u8*>(rd32(node + 0x20));
                i32 index = -1, k = 0;
                for (const u8* w = head; w && k < 16; w = reinterpret_cast<const u8*>(rd32(w + 0x0c)), ++k)
                    if (w == cur) index = k;
                append(line, n, sizeof line, "L");
                append_i(line, n, sizeof line, index);
                if (cur) {
                    const u8* v0 = cur + 0x18;
                    const bool local = rd32(v0) == rd32(v0 + 0x0c) && rd32(v0 + 4) == rd32(v0 + 0x10) &&
                        rd32(v0 + 8) == rd32(v0 + 0x14);
                    append(line, n, sizeof line, local ? "l" : "w");
                }
            }
            append(line, n, sizeof line, ";");
        }
    }
    u32 written = 0;
    WriteFile(g_probe, line, n, &written, nullptr);
    WriteFile(g_probe, "\n", 1, &written, nullptr);
}

// The mission statistics block (DAT_10177e80, 0xd6 bytes, written to MW2CAR.CFG by
// FUN_10044580 as SimMain exits), logged when the game tears the renderer down.
void probe_term() {
    if (!g_probe) return;
    const u8* base = static_cast<const u8*>(GetModuleHandleA("MW2.DLL"));
    if (!base) return;
    char line[600]; u32 n = 0;
    append(line, n, sizeof line, "probe term frame=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(base + 0x1017ef94 - 0x10000000u));
    append(line, n, sizeof line, " over=");
    append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(base + 0x10184848 - 0x10000000u));
    append(line, n, sizeof line, " stats=");
    for (u32 i = 0; i < 0xd6; ++i) append_u(line, n, sizeof line, base[0x10177e80 - 0x10000000u + i], 16, 2);
    u32 written = 0;
    WriteFile(g_probe, line, n, &written, nullptr);
    WriteFile(g_probe, "\n", 1, &written, nullptr);
}

// ---- WAIL32 and MCI call log (MW2_CIF_SOUND) ----------------------------------
// MW2.DLL's imports from wail32.dll and WINMM!mciSendCommandA are redirected (import table
// entries in process memory; nothing on disk) to wrappers that call the real function and
// append one line per event: the frame, the game tick (DAT_1017ef94) and the channel the
// sample handle belongs to in the DAT_10183a70 block (FUN_100316e0 / FUN_10031ac0: handles
// at +4, sound id +0x4a8, priority +0x4e8, volume +0x468, pan +0x428, start tick +0x3a8;
// the count at +0x44). Diagnostics only.
void* g_sound = nullptr;
using Fn1 = u32(__stdcall*)(u32);
using Fn2 = u32(__stdcall*)(u32, u32);
using Fn3 = u32(__stdcall*)(u32, u32, u32);
using Fn4 = u32(__stdcall*)(u32, u32, u32, u32);
Fn1 g_real_start_sample, g_real_end_sample, g_real_stop_sample, g_real_resume_sample, g_real_init_sample;
Fn2 g_real_set_volume, g_real_set_pan, g_real_set_rate, g_real_set_loop;
Fn3 g_real_alloc_file;
Fn4 g_real_load_buffer, g_real_mci;
struct HandleState { u32 handle; i32 vol, pan, rate, loop; i32 vol_tick, pan_tick, rate_tick; };
HandleState g_handles[32];
u32 g_handle_count = 0;

const u8* mw2_base() { return static_cast<const u8*>(GetModuleHandleA("MW2.DLL")); }
i32 mw2_i32(const u8* base, u32 va) { return *reinterpret_cast<const i32*>(base + (va - 0x10000000u)); }

HandleState& handle_state(u32 handle) {
    for (u32 i = 0; i < g_handle_count; ++i)
        if (g_handles[i].handle == handle) return g_handles[i];
    HandleState& s = g_handles[g_handle_count < 32 ? g_handle_count++ : 31];
    s = {handle, -1, -1, -1, -1, -100000, -100000, -100000};
    return s;
}

void sound_write(const char* line, u32 n) {
    u32 written = 0;
    WriteFile(g_sound, line, n, &written, nullptr);
    WriteFile(g_sound, "\n", 1, &written, nullptr);
}

// "snd frame=F tick=T <what> h=0x.. ch=i id=0x.. pri=0x.. vol=V pan=P st=S" plus `extra`.
void sound_event(const char* what, u32 handle, const char* extra = nullptr, i32 extra_value = 0) {
    const u8* base = mw2_base();
    if (!g_sound || !base) return;
    char line[256]; u32 n = 0;
    append(line, n, sizeof line, "snd frame=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
    append(line, n, sizeof line, " ");
    append(line, n, sizeof line, what);
    append(line, n, sizeof line, " h=0x");
    append_u(line, n, sizeof line, handle, 16);
    const u8* block = reinterpret_cast<const u8*>(mw2_i32(base, 0x10183a70));
    if (block) {
        const i32 count = *reinterpret_cast<const i32*>(block + 0x44);
        for (i32 i = 0; i < count && i < 32; ++i) {
            if (*reinterpret_cast<const u32*>(block + 4 + static_cast<u32>(i) * 4) != handle) continue;
            append(line, n, sizeof line, " ch=");
            append_i(line, n, sizeof line, i);
            append(line, n, sizeof line, " id=0x");
            append_u(line, n, sizeof line, *reinterpret_cast<const u32*>(block + 0x4a8 + static_cast<u32>(i) * 4), 16);
            append(line, n, sizeof line, " pri=0x");
            append_u(line, n, sizeof line, *reinterpret_cast<const u16*>(block + 0x4e8 + static_cast<u32>(i) * 2), 16);
            append(line, n, sizeof line, " vol=");
            append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(block + 0x468 + static_cast<u32>(i) * 4));
            append(line, n, sizeof line, " pan=");
            append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(block + 0x428 + static_cast<u32>(i) * 4));
            append(line, n, sizeof line, " st=");
            append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(block + 0x3a8 + static_cast<u32>(i) * 4));
            append(line, n, sizeof line, " active=");
            append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(block + 0x48 + static_cast<u32>(i) * 4));
            break;
        }
    }
    // The voice sample's user data 0 is &DAT_101839d0 (FUN_100316e0 param_4).
    const HandleState& s = handle_state(handle);
    append(line, n, sizeof line, " rate=");
    append_i(line, n, sizeof line, s.rate);
    append(line, n, sizeof line, " loop=");
    append_i(line, n, sizeof line, s.loop);
    if (extra) {
        append(line, n, sizeof line, " ");
        append(line, n, sizeof line, extra);
        append_i(line, n, sizeof line, extra_value);
    }
    sound_write(line, n);
}

u32 __stdcall hook_start_sample(u32 s) { sound_event("start", s); return g_real_start_sample(s); }
u32 __stdcall hook_end_sample(u32 s) { sound_event("end", s); return g_real_end_sample(s); }
u32 __stdcall hook_stop_sample(u32 s) { sound_event("stop", s); return g_real_stop_sample(s); }
u32 __stdcall hook_resume_sample(u32 s) { sound_event("resume", s); return g_real_resume_sample(s); }
u32 __stdcall hook_init_sample(u32 s) {
    HandleState& h = handle_state(s);
    h = {s, -1, -1, -1, -1, -100000, -100000, -100000};
    const u32 r = g_real_init_sample(s);
    sound_event("init", s);
    return r;
}
// Volume, pan and rate are re-set every service (FUN_10031500, FUN_10031ac0); a change is
// logged at most every 0.2 s (36 ticks) per handle, the first one always.
bool rate_limited(i32& last_tick, i32 now) {
    if (now - last_tick < 36 && last_tick != -100000) return true;
    last_tick = now;
    return false;
}
u32 __stdcall hook_set_volume(u32 s, u32 v) {
    HandleState& h = handle_state(s);
    const u8* base = mw2_base();
    if (static_cast<i32>(v) != h.vol && base && !rate_limited(h.vol_tick, mw2_i32(base, 0x1017ef94))) {
        h.vol = static_cast<i32>(v);
        sound_event("volume", s, "v=", h.vol);
    }
    return g_real_set_volume(s, v);
}
u32 __stdcall hook_set_pan(u32 s, u32 v) {
    HandleState& h = handle_state(s);
    const u8* base = mw2_base();
    if (static_cast<i32>(v) != h.pan && base && !rate_limited(h.pan_tick, mw2_i32(base, 0x1017ef94))) {
        h.pan = static_cast<i32>(v);
        sound_event("pan", s, "v=", h.pan);
    }
    return g_real_set_pan(s, v);
}
u32 __stdcall hook_set_rate(u32 s, u32 v) {
    HandleState& h = handle_state(s);
    const u8* base = mw2_base();
    if (static_cast<i32>(v) != h.rate && base && !rate_limited(h.rate_tick, mw2_i32(base, 0x1017ef94))) {
        h.rate = static_cast<i32>(v);
        sound_event("rate", s, "v=", h.rate);
    }
    return g_real_set_rate(s, v);
}
u32 __stdcall hook_set_loop(u32 s, u32 v) {
    HandleState& h = handle_state(s);
    if (static_cast<i32>(v) != h.loop) { h.loop = static_cast<i32>(v); sound_event("loop", s, "v=", h.loop); }
    return g_real_set_loop(s, v);
}
u32 __stdcall hook_load_buffer(u32 s, u32 which, u32 buffer, u32 len) {
    if (len == 0) sound_event("eos-mark", s, "buf=", static_cast<i32>(which));
    return g_real_load_buffer(s, which, buffer, len);
}
u32 __stdcall hook_alloc_file(u32 driver, u32 file, u32 size) {
    const u32 r = g_real_alloc_file(driver, file, size);
    if (g_sound) {
        char line[200]; u32 n = 0;
        append(line, n, sizeof line, "snd frame=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " file h=0x");
        append_u(line, n, sizeof line, r, 16);
        append(line, n, sizeof line, " bytes=");
        append_u(line, n, sizeof line, size);
        const u8* p = reinterpret_cast<const u8*>(file);
        append(line, n, sizeof line, " head=");
        for (u32 i = 0; p && i < 16; ++i) append_u(line, n, sizeof line, p[i], 16, 2);
        sound_write(line, n);
    }
    return r;
}
// mciSendCommandA: MCI_OPEN 0x803, MCI_CLOSE 0x804, MCI_PLAY 0x806, MCI_SEEK 0x807, MCI_STOP
// 0x808, MCI_PAUSE 0x809, MCI_SET 0x80d, MCI_STATUS 0x814, MCI_RESUME 0x855. Status polls
// are logged when their (item, return) pair changes.
u32 g_last_status_item = 0xffffffffu, g_last_status_return = 0xffffffffu;
u32 __stdcall hook_mci(u32 device, u32 message, u32 flags, u32 param) {
    const u32 r = g_real_mci(device, message, flags, param);
    if (!g_sound) return r;
    const u32* p = reinterpret_cast<const u32*>(param);
    if (message == 0x814 && p) {
        if (p[2] == g_last_status_item && p[1] == g_last_status_return) return r;
        g_last_status_item = p[2];
        g_last_status_return = p[1];
    }
    const u8* base = mw2_base();
    char line[200]; u32 n = 0;
    append(line, n, sizeof line, "snd frame=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, base ? mw2_i32(base, 0x1017ef94) : 0);
    append(line, n, sizeof line, " mci dev=");
    append_u(line, n, sizeof line, device);
    append(line, n, sizeof line, " msg=0x");
    append_u(line, n, sizeof line, message, 16);
    append(line, n, sizeof line, " flags=0x");
    append_u(line, n, sizeof line, flags, 16);
    if (p && (message == 0x806 || message == 0x807)) {
        append(line, n, sizeof line, " from=");
        append_u(line, n, sizeof line, p[1]);
        append(line, n, sizeof line, " to=");
        append_u(line, n, sizeof line, p[2]);
    }
    if (p && message == 0x814) {
        append(line, n, sizeof line, " item=0x");
        append_u(line, n, sizeof line, p[2], 16);
        append(line, n, sizeof line, " track=");
        append_u(line, n, sizeof line, p[3]);
        append(line, n, sizeof line, " value=");
        append_u(line, n, sizeof line, p[1]);
    }
    append(line, n, sizeof line, " ret=");
    append_u(line, n, sizeof line, r);
    sound_write(line, n);
    return r;
}

extern "C" int mw2_patch_module_import(const char*, const char*, const char*, void*, void**);
template <class F> void hook(const char* dll, const char* name, F replacement, F& real) {
    void* original = nullptr;
    if (mw2_patch_module_import("MW2.DLL", dll, name, reinterpret_cast<void*>(replacement), &original))
        real = reinterpret_cast<F>(original);
}
void install_sound_log() {
    char path[260];
    if (!(GetEnvironmentVariableA("MW2_CIF_SOUND", path, sizeof path) - 1 < sizeof path - 1)) return;
    g_sound = CreateFileA(path, 0x40000000u, 1, nullptr, 2, 0x80, nullptr);
    if (g_sound == reinterpret_cast<void*>(-1)) { g_sound = nullptr; return; }
    hook("wail32.dll", "_AIL_start_sample@4", &hook_start_sample, g_real_start_sample);
    hook("wail32.dll", "_AIL_end_sample@4", &hook_end_sample, g_real_end_sample);
    hook("wail32.dll", "_AIL_stop_sample@4", &hook_stop_sample, g_real_stop_sample);
    hook("wail32.dll", "_AIL_resume_sample@4", &hook_resume_sample, g_real_resume_sample);
    hook("wail32.dll", "_AIL_init_sample@4", &hook_init_sample, g_real_init_sample);
    hook("wail32.dll", "_AIL_set_sample_volume@8", &hook_set_volume, g_real_set_volume);
    hook("wail32.dll", "_AIL_set_sample_pan@8", &hook_set_pan, g_real_set_pan);
    hook("wail32.dll", "_AIL_set_sample_playback_rate@8", &hook_set_rate, g_real_set_rate);
    hook("wail32.dll", "_AIL_set_sample_loop_count@8", &hook_set_loop, g_real_set_loop);
    hook("wail32.dll", "_AIL_load_sample_buffer@16", &hook_load_buffer, g_real_load_buffer);
    hook("wail32.dll", "_AIL_allocate_file_sample@12", &hook_alloc_file, g_real_alloc_file);
    hook("WINMM.dll", "mciSendCommandA", &hook_mci, g_real_mci);
    char line[120]; u32 n = 0;
    append(line, n, sizeof line, "snd hooks start=");
    append_u(line, n, sizeof line, g_real_start_sample != nullptr);
    append(line, n, sizeof line, " volume=");
    append_u(line, n, sizeof line, g_real_set_volume != nullptr);
    append(line, n, sizeof line, " mci=");
    append_u(line, n, sizeof line, g_real_mci != nullptr);
    sound_write(line, n);
}

// ---- RNG trace ----------------------------------------------------------------
// MW2_CIF_RNG=<file>: one line per FUN_1003b6f0 draw (the 127-value ring at 0x1008da50,
// cursor DAT_1018dc14, bound in ECX): the frame, the game tick (DAT_1017ef94), the caller's
// return address, the bound, the ring index and the result. Unlike the other diagnostics this
// writes to MW2.DLL: its first eight bytes (PUSH ESI; PUSH EDI; MOV EDI,[0x1018dc14]) become
// a jump to a trampoline that logs, runs those instructions and resumes at 0x1003b6f8, so the
// draw itself is unchanged. Lines are buffered and written at each frame's end.
void* g_rng = nullptr;
char g_rng_buffer[1 << 16];
u32 g_rng_used = 0;
u8 g_rng_trampoline[48];

void rng_flush() {
    if (!g_rng || !g_rng_used) return;
    u32 written = 0;
    WriteFile(g_rng, g_rng_buffer, g_rng_used, &written, nullptr);
    g_rng_used = 0;
}

extern "C" void __cdecl rng_record(u32 caller, u32 bound, u32 esi) {
    const u8* base = mw2_base();
    if (!base) return;
    // The AI code keeps its mover in ESI (FUN_10023460 at 0x10023484 / 0x100234dd): the mover
    // index when ESI is one of DAT_10113e50's records.
    i32 mover = -1;
    const i32 movers = mw2_i32(base, 0x101807f0);
    for (i32 k = 0; k < movers && k < 64; ++k)
        if (static_cast<u32>(mw2_i32(base, 0x10113e50 + static_cast<u32>(k) * 4)) == esi) mover = k;
    const i32 index = mw2_i32(base, 0x1018dc14) + 1;
    const i32 raw = mw2_i32(base, 0x1008da4c + 4u * static_cast<u32>(index));
    char line[160]; u32 n = 0;
    append(line, n, sizeof line, "rng f=");
    if (g_initialised) append_u(line, n, sizeof line, g_frame); else append(line, n, sizeof line, "-");
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
    append(line, n, sizeof line, " at=0x");
    append_u(line, n, sizeof line, caller - reinterpret_cast<u32>(base) + 0x10000000u, 16);
    append(line, n, sizeof line, " bound=");
    append_i(line, n, sizeof line, static_cast<i32>(bound));
    append(line, n, sizeof line, " i=");
    append_i(line, n, sizeof line, index);
    append(line, n, sizeof line, " v=");
    append_i(line, n, sizeof line, static_cast<i32>(bound) ? raw % static_cast<i32>(bound) : 0);
    if (mover >= 0) {
        append(line, n, sizeof line, " m=");
        append_i(line, n, sizeof line, mover);
    }
    append(line, n, sizeof line, "\n");
    if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
    for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
}

// Call-site hooks for the same log: a CALL rel32 in MW2.DLL is pointed at a trampoline that
// calls the original function with the same registers and stack arguments, then logs the
// result with ECX, EDX and the arguments. Used for FUN_10020940 (the avoidance side) at
// 0x100205bf and FUN_100154a0 (the fire line) at 0x10023514.
enum CallTag : u32 { kCallSide = 1, kCallLine = 2, kCallGround = 3, kCallThrottle = 4, kCallTransition = 5,
                     kCallShot = 6, kCallMechHit = 7, kCallSound = 8, kCallStatic = 9 };
u8 g_call_trampolines[19][96];
i32 g_mech_hit_victim = -1;  // FUN_100145a0's victim, for the projectile end that follows.

i32 mover_of(const u8* base, u32 pointer) {
    const i32 movers = mw2_i32(base, 0x101807f0);
    for (i32 k = 0; k < movers && k < 64; ++k) {
        const u32 record = static_cast<u32>(mw2_i32(base, 0x10113e50 + static_cast<u32>(k) * 4));
        if (record == pointer || (record && *reinterpret_cast<const u32*>(record) == pointer)) return k;
    }
    return -1;
}

extern "C" void __cdecl call_record(u32 tag, u32 result, const u32* frame) {
    const u8* base = mw2_base();
    if (!base) return;
    char line[480]; u32 n = 0;
    const auto f = [](u32 bits) { return static_cast<i32>(__builtin_bit_cast(float, bits)); };
    const auto rec_at = [&](i32 mover) {
        return mover >= 0 && mover < 64 ? reinterpret_cast<const u8*>(mw2_i32(base, 0x10113e50 + static_cast<u32>(mover) * 4)) : nullptr;
    };
    const auto put_pos = [&](const char* label, const u8* rec) {
        append(line, n, sizeof line, label);
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, rec ? static_cast<i32>(*reinterpret_cast<const float*>(rec + 0x50 + 4 * k)) : 0);
        }
    };
    if (tag == kCallShot) {
        // FUN_10042310 from FUN_10041510 (0x10041763): ECX the shooter's weapon system (+0x04 the
        // mover, +0xb0 the aim range FUN_10042060 left), EDX the projectile node, args the
        // direction and the spread flag. The projectile is the 0x50-byte record of
        // DAT_100875b0 whose node +0x2c is EDX: kind +0x00, damage +0x44, target +0x30 / +0x34.
        // Then the node's start +0x30.., and the player's and the target mover's positions.
        const u8* shooter = reinterpret_cast<const u8*>(frame[0]);
        i32 slot = -1;
        for (u32 k = 0; k < 0xaf; ++k)
            if (static_cast<u32>(mw2_i32(base, 0x100875b0 + k * 0x50 + 0x2c)) == frame[1]) slot = static_cast<i32>(k);
        const u32 record = 0x100875b0u + static_cast<u32>(slot < 0 ? 0 : slot) * 0x50u;
        const u8* node = reinterpret_cast<const u8*>(frame[1]);
        append(line, n, sizeof line, "shot f=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tick=");
        append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
        append(line, n, sizeof line, " m=");
        append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(shooter + 4));
        append(line, n, sizeof line, " p=");
        append_i(line, n, sizeof line, slot);
        append(line, n, sizeof line, " k=");
        append_i(line, n, sizeof line, mw2_i32(base, record));
        append(line, n, sizeof line, " dmg=");
        append_i(line, n, sizeof line, mw2_i32(base, record + 0x44));
        append(line, n, sizeof line, " tgt=");
        append_u(line, n, sizeof line, static_cast<u32>(mw2_i32(base, record + 0x34)), 16);
        append(line, n, sizeof line, "/");
        append_i(line, n, sizeof line, mw2_i32(base, record + 0x30));
        append(line, n, sizeof line, " range=");
        append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(shooter + 0xb0));
        // The eased convergence +0xa0 the shot aims at, and FUN_100421a0's aim-ray origin: the
        // node at +0x44, world position +0x60..+0x68 (FUN_1000fe80).
        append(line, n, sizeof line, " conv=");
        append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(shooter + 0xa0));
        append(line, n, sizeof line, " eye=");
        if (const u8* eye = *reinterpret_cast<u8* const*>(shooter + 0x44))
            for (u32 k = 0; k < 3; ++k) {
                if (k) append(line, n, sizeof line, ",");
                append_i(line, n, sizeof line, f(*reinterpret_cast<const u32*>(eye + 0x60 + 4 * k)));
            }
        append(line, n, sizeof line, " from=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, f(*reinterpret_cast<const u32*>(node + 0x30 + 4 * k)));
        }
        append(line, n, sizeof line, " dir=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, static_cast<i32>(__builtin_bit_cast(float, frame[3 + k]) * 10000.0f));
        }
        append(line, n, sizeof line, " sp=");
        append_i(line, n, sizeof line, static_cast<i32>(frame[6]));
        put_pos(" player=", rec_at(mw2_i32(base, 0x1017f0a8)));
        if ((mw2_i32(base, record + 0x34) & 0xf00) == 0x200) put_pos(" tpos=", rec_at(mw2_i32(base, record + 0x30)));
        append(line, n, sizeof line, "\n");
        if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
        for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
        (void)result;
        return;
    }
    if (tag == kCallSound) {
        // FUN_100316e0 (ECX the distance delay, EDX the angle; args the sound id, data, volume,
        // master, pan, rate, forced channel and priority word) and its result: the channel
        // taken, or a refusal (-8 every pool channel busy at an equal or higher priority).
        if (!g_sound) return;
        append(line, n, sizeof line, "snd frame=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tick=");
        append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
        append(line, n, sizeof line, " req at=0x");
        append_u(line, n, sizeof line, frame[2] - 5 - reinterpret_cast<u32>(base) + 0x10000000u, 16);
        append(line, n, sizeof line, " id=0x");
        append_u(line, n, sizeof line, frame[3], 16);
        append(line, n, sizeof line, " delay=");
        append_i(line, n, sizeof line, static_cast<i32>(frame[0]));
        append(line, n, sizeof line, " vol=");
        append_i(line, n, sizeof line, static_cast<i32>(frame[5]));
        append(line, n, sizeof line, " pri=0x");
        append_u(line, n, sizeof line, frame[10] & 0xffffu, 16);
        append(line, n, sizeof line, " -> ");
        append_i(line, n, sizeof line, static_cast<i32>(result));
        sound_write(line, n);
        return;
    }
    if (tag == kCallStatic) {
        // FUN_1000bd50 from FUN_100196a0 (0x10019d95): ECX the mover, EDX where it leaves the
        // static node it met; args the mover met (pointer to its object pointer), the move
        // and the resolved position. A nonzero result is a contact: the mover, its position,
        // the node's world centre (+0x34) and radius (+0x40), or the other mover's id.
        if (!g_sound || !result) return;
        i32 who = -1;  // DAT_10113e50 holds the objects; an object's mover is at +0x20.
        for (i32 k = 0; k < mw2_i32(base, 0x101807f0) && k < 64; ++k) {
            const u32 record = static_cast<u32>(mw2_i32(base, 0x10113e50 + static_cast<u32>(k) * 4));
            if (record && *reinterpret_cast<const u32*>(record + 0x20) == frame[0]) who = k;
        }
        if (who < 1 || who > 8) return;
        const u8* object = *reinterpret_cast<u8* const*>(frame[0]);
        append(line, n, sizeof line, "snd frame=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tick=");
        append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
        append(line, n, sizeof line, " static m=");
        append_i(line, n, sizeof line, who);
        append(line, n, sizeof line, " r=");
        append_i(line, n, sizeof line, static_cast<i32>(result));
        put_pos(" pos=", object);
        const u8* node = frame[1] ? *reinterpret_cast<u8* const*>(frame[1]) : nullptr;
        if (node) {
            append(line, n, sizeof line, " node=");
            for (u32 k = 0; k < 3; ++k) {
                if (k) append(line, n, sizeof line, ",");
                append_i(line, n, sizeof line, f(*reinterpret_cast<const u32*>(node + 0x34 + k * 4)));
            }
            append(line, n, sizeof line, " nr=");
            append_i(line, n, sizeof line, f(*reinterpret_cast<const u32*>(node + 0x40)));
        }
        // The mover slot is not cleared on a static contact, so it is read only without one.
        const u8* other = !node && frame[3] ? *reinterpret_cast<u8* const*>(frame[3]) : nullptr;
        if (other) {
            append(line, n, sizeof line, " other=");
            append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(other + 4));
        }
        sound_write(line, n);
        return;
    }
    if (tag == kCallMechHit) {  // FUN_100145a0 at 0x10042e18: ECX the shooter, EDX the victim.
        g_mech_hit_victim = static_cast<i32>(frame[1]);
        (void)result;
        return;
    }
    if (tag == kCallTransition) {
        // FUN_10014290 (ECX the mover record, EDX the state, then the target and push flag):
        // the call site, the requested state and target, then the state +0x14a and target
        // +0x14e it left, and the control throttle +0x08 and rudder +0x0c.
        const u8* rec = reinterpret_cast<const u8*>(frame[0]);
        const u8* controls = *reinterpret_cast<u8* const*>(rec + 0x4c);
        append(line, n, sizeof line, "trn f=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tick=");
        append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
        append(line, n, sizeof line, " m=");
        append_i(line, n, sizeof line, mover_of(base, frame[0]));
        append(line, n, sizeof line, " at=");
        append_u(line, n, sizeof line, frame[2] - 5 - reinterpret_cast<u32>(base) + 0x10000000u, 16);
        append(line, n, sizeof line, " req=");
        append_i(line, n, sizeof line, static_cast<i16>(frame[1]));
        append(line, n, sizeof line, "/");
        append_u(line, n, sizeof line, frame[3] & 0xffffu, 16);
        append(line, n, sizeof line, " push=");
        append_i(line, n, sizeof line, static_cast<i32>(frame[4]));
        append(line, n, sizeof line, " now=");
        append_i(line, n, sizeof line, *reinterpret_cast<const i16*>(rec + 0x14a));
        append(line, n, sizeof line, "/");
        append_u(line, n, sizeof line, *reinterpret_cast<const u16*>(rec + 0x14e), 16);
        append(line, n, sizeof line, " th=");
        append_i(line, n, sizeof line, controls ? static_cast<i32>(*reinterpret_cast<const float*>(controls + 0x08) * 10000.0f) : -99);
        append(line, n, sizeof line, " rd=");
        append_i(line, n, sizeof line, controls ? static_cast<i32>(*reinterpret_cast<const float*>(controls + 0x0c)) : -99);
        append(line, n, sizeof line, "\n");
        if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
        for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
        (void)result;
        return;
    }
    if (tag == kCallThrottle) {
        // FUN_10013950 from state 5 (0x1001368d): ECX the mover record, the range argument,
        // its horizontal +0xc0 and targets +0xdc / +0x14c, and the rudder it reads (control +0x0c).
        const u8* rec = reinterpret_cast<const u8*>(frame[0]);
        const auto fv = [](u32 bits) { return __builtin_bit_cast(float, bits); };
        append(line, n, sizeof line, "thr f=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tick=");
        append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
        append(line, n, sizeof line, " m=");
        append_i(line, n, sizeof line, mover_of(base, frame[0]));
        append(line, n, sizeof line, " hz=");
        append_i(line, n, sizeof line, static_cast<i32>(*reinterpret_cast<const float*>(rec + 0xc0)));
        append(line, n, sizeof line, " range=");
        append_i(line, n, sizeof line, static_cast<i32>(fv(frame[3])));
        append(line, n, sizeof line, " dc=");
        append_u(line, n, sizeof line, *reinterpret_cast<const u32*>(rec + 0xdc) & 0xffffu, 16);
        append(line, n, sizeof line, " st=");
        append_u(line, n, sizeof line, *reinterpret_cast<const u16*>(rec + 0x14c), 16);
        const u8* controls = *reinterpret_cast<u8* const*>(rec + 0x4c);
        append(line, n, sizeof line, " rd=");
        append_i(line, n, sizeof line, controls ? static_cast<i32>(*reinterpret_cast<const float*>(controls + 0x0c)) : -99);
        append(line, n, sizeof line, "\n");
        if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
        for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
        (void)result;
        return;
    }
    if (tag == kCallGround) {
        // FUN_100196a0's ground selection (FUN_100105e0, 0x10019ee3 / 0x1001a16f): the mover
        // from ESI (the PUSHAD block below the frame), the query point, then the selected
        // normal DAT_1017f794 and the shared face normal DAT_1017f788 it left, times 1000.
        const auto g = [&](u32 va) { return static_cast<i32>(*reinterpret_cast<const float*>(base + (va - 0x10000000u)) * 1000.0f); };
        append(line, n, sizeof line, "gnd f=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tick=");
        append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
        append(line, n, sizeof line, " m=");
        append_i(line, n, sizeof line, mover_of(base, frame[-7]));
        append(line, n, sizeof line, " q=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, f(frame[3 + k]));
        }
        append(line, n, sizeof line, " sel=");
        for (u32 k = 0; k < 3; ++k) { if (k) append(line, n, sizeof line, ","); append_i(line, n, sizeof line, g(0x1017f794 + 4 * k)); }
        append(line, n, sizeof line, " scr=");
        for (u32 k = 0; k < 3; ++k) { if (k) append(line, n, sizeof line, ","); append_i(line, n, sizeof line, g(0x1017f788 + 4 * k)); }
        append(line, n, sizeof line, "\n");
        if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
        for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
        (void)result;
        return;
    }
    append(line, n, sizeof line, tag == kCallSide ? "side f=" : "line f=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
    append(line, n, sizeof line, " m=");
    append_i(line, n, sizeof line, mover_of(base, frame[0]));
    if (tag == kCallSide) { // ECX the mover's object, EDX the hit node, args its position.
        const u8* node = reinterpret_cast<const u8*>(frame[1]);
        append(line, n, sizeof line, " node=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, f(*reinterpret_cast<const u32*>(node + 0x34 + k * 4)));
        }
        append(line, n, sizeof line, " r=");
        append_i(line, n, sizeof line, f(*reinterpret_cast<const u32*>(node + 0x40)));
        append(line, n, sizeof line, " pos=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, f(frame[3 + k]));
        }
        append(line, n, sizeof line, " h=");
        append_i(line, n, sizeof line, f(*reinterpret_cast<const u32*>(frame[0] + 0x60)));
    }
    append(line, n, sizeof line, " -> ");
    append_i(line, n, sizeof line, static_cast<i32>(result));
    append(line, n, sizeof line, "\n");
    if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
    for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
}

// A hook that logs before the call: the CALL rel32 at the site goes to a trampoline that
// passes its PUSHAD block (EDI, ESI, EBP, ESP, EBX, EDX, ECX, EAX, then the return address and
// the stack arguments) to pre_record and jumps on to the original function.
enum PreTag : u32 { kPreEnd = 1, kPreEffect = 2, kPreFace = 3, kPreRemap = 4 };

extern "C" void __cdecl pre_record(u32 tag, const u32* regs) {
    const u8* base = mw2_base();
    if (!base) return;
    if (tag == kPreFace || tag == kPreRemap) {
        // MW2_CIF_FACES, in the frame MW2_CIF_PRIMS logs, among its primitives. "remap": the
        // face FUN_1002a0c0 is asked to map (ECX the face record, the argument its attribute
        // word; +0x20 points at the mesh header, whose words 0 and 2 and dword +0x24 the map
        // reads). "face": the polygon FUN_10026b30 is handed (ECX its vertex count, the
        // arguments the mapped attribute and the clip mask); its primitives follow.
        if (!g_prims || g_frame != g_prims_frame) return;
        char line[160]; u32 n = 0;
        if (tag == kPreFace) {
            append(line, n, sizeof line, "face attr=0x");
            append_u(line, n, sizeof line, regs[9] & 0xffffu, 16);
            append(line, n, sizeof line, " n=");
            append_i(line, n, sizeof line, static_cast<i32>(regs[6]));
            append(line, n, sizeof line, " mask=0x");
            append_u(line, n, sizeof line, regs[10], 16);
        } else {
            const u8* face = reinterpret_cast<const u8*>(regs[6]);
            const u8* header = *reinterpret_cast<const u8* const*>(face + 0x20);
            append(line, n, sizeof line, "remap attr=0x");
            append_u(line, n, sizeof line, regs[9] & 0xffffu, 16);
            append(line, n, sizeof line, " header=0x");
            append_u(line, n, sizeof line, *reinterpret_cast<const u16*>(header), 16);
            append(line, n, sizeof line, ",0x");
            append_u(line, n, sizeof line, *reinterpret_cast<const u16*>(header + 2), 16);
            append(line, n, sizeof line, " kind=");
            append_i(line, n, sizeof line, *reinterpret_cast<const i32*>(header + 0x24));
            append(line, n, sizeof line, " depth=");
            append_i(line, n, sizeof line, static_cast<i32>(__builtin_bit_cast(float, regs[10])));
        }
        append(line, n, sizeof line, "\n");
        u32 written = 0;
        WriteFile(g_prims, line, n, &written, nullptr);
        return;
    }
    if (tag == kPreEffect) {
        // FUN_100433b0 (the effect spawn): EDX the type and flags, ECX the shooter, the args
        // the position and the back point; the site is the return address less 5.
        const auto f = [](u32 bits) { return static_cast<i32>(__builtin_bit_cast(float, bits)); };
        char line[200]; u32 n = 0;
        append(line, n, sizeof line, "fx f=");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tick=");
        append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
        append(line, n, sizeof line, " site=0x");
        append_u(line, n, sizeof line, regs[8] - 5 - reinterpret_cast<u32>(base) + 0x10000000u, 16);
        append(line, n, sizeof line, " flags=0x");
        append_u(line, n, sizeof line, regs[5], 16);
        append(line, n, sizeof line, " shooter=");
        append_i(line, n, sizeof line, static_cast<i32>(regs[6]));
        append(line, n, sizeof line, " at=");
        for (u32 k = 0; k < 3; ++k) {
            if (k) append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, f(regs[9 + k]));
        }
        append(line, n, sizeof line, "\n");
        if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
        for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
        return;
    }
    if (tag != kPreEnd) return;
    // FUN_10043310 from FUN_100427b0 (0x10042f76 hit, 0x10042fad expiry): ECX the projectile,
    // EDX 1 for an impact, the args the impact point. The record still holds kind +0x00, flags
    // +0x04 (0x100 a mech, 0x200 a target, 0x400 the ground), age +0x20, life +0x24, shooter +0x40.
    const u32 record = 0x100875b0u + regs[6] * 0x50u;
    const auto f = [](u32 bits) { return static_cast<i32>(__builtin_bit_cast(float, bits)); };
    char line[200]; u32 n = 0;
    append(line, n, sizeof line, "pend f=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " tick=");
    append_i(line, n, sizeof line, mw2_i32(base, 0x1017ef94));
    append(line, n, sizeof line, " p=");
    append_i(line, n, sizeof line, static_cast<i32>(regs[6]));
    append(line, n, sizeof line, " hit=");
    append_i(line, n, sizeof line, static_cast<i32>(regs[5]));
    append(line, n, sizeof line, " k=");
    append_i(line, n, sizeof line, mw2_i32(base, record));
    append(line, n, sizeof line, " fl=");
    append_u(line, n, sizeof line, static_cast<u32>(mw2_i32(base, record + 0x04)), 16);
    append(line, n, sizeof line, " sh=");
    append_i(line, n, sizeof line, mw2_i32(base, record + 0x40));
    append(line, n, sizeof line, " v=");
    append_i(line, n, sizeof line, (mw2_i32(base, record + 0x04) & 0x100) ? g_mech_hit_victim : -1);
    append(line, n, sizeof line, " age=");
    append_i(line, n, sizeof line, mw2_i32(base, record + 0x20));
    append(line, n, sizeof line, " at=");
    for (u32 k = 0; k < 3; ++k) {
        if (k) append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, f(regs[9 + k]));
    }
    append(line, n, sizeof line, "\n");
    g_mech_hit_victim = -1;
    if (g_rng_used + n > sizeof g_rng_buffer) rng_flush();
    for (u32 k = 0; k < n; ++k) g_rng_buffer[g_rng_used++] = line[k];
}

u8 g_pre_trampolines[16][32];

bool install_pre_hook(u8* base, u32 site_va, PreTag tag, u8* t) {
    u8* site = base + (site_va - 0x10000000u);
    if (site[0] != 0xe8) return false;
    i32 rel = 0;
    for (int i = 0; i < 4; ++i) rel |= static_cast<i32>(site[1 + i]) << (8 * i);
    const u32 target = reinterpret_cast<u32>(site + 5) + static_cast<u32>(rel);
    u32 k = 0;
    const auto put = [&](u8 b) { t[k++] = b; };
    const auto put32 = [&](u32 v) { for (int i = 0; i < 4; ++i) put(static_cast<u8>(v >> (8 * i))); };
    put(0x60);                                              // PUSHAD
    put(0x54);                                              // PUSH ESP (the PUSHAD block)
    put(0x68); put32(tag);                                  // PUSH tag
    put(0xb8); put32(reinterpret_cast<u32>(&pre_record)); put(0xff); put(0xd0);
    put(0x83); put(0xc4); put(0x08);                        // ADD ESP, 8
    put(0x61);                                              // POPAD
    put(0x68); put32(target); put(0xc3);                    // PUSH the original; RET
    u32 old = 0;
    if (!VirtualProtect(t, 32, 0x40, &old) || !VirtualProtect(site, 5, 0x40, &old)) return false;
    const u32 jump = reinterpret_cast<u32>(t) - reinterpret_cast<u32>(site + 5);
    for (int i = 0; i < 4; ++i) site[1 + i] = static_cast<u8>(jump >> (8 * i));
    VirtualProtect(site, 5, old, &old);
    return true;
}

bool install_call_hook(u8* base, u32 site_va, u32 args, CallTag tag, u8* t) {
    u8* site = base + (site_va - 0x10000000u);
    if (site[0] != 0xe8) return false;
    i32 rel = 0;
    for (int i = 0; i < 4; ++i) rel |= static_cast<i32>(site[1 + i]) << (8 * i);
    const u32 target = reinterpret_cast<u32>(site + 5) + static_cast<u32>(rel);
    u32 k = 0;
    const auto put = [&](u8 b) { t[k++] = b; };
    const auto put32 = [&](u32 v) { for (int i = 0; i < 4; ++i) put(static_cast<u8>(v >> (8 * i))); };
    put(0x52); put(0x51);                                   // PUSH EDX; PUSH ECX
    for (u32 i = 0; i < args; ++i) { put(0xff); put(0x74); put(0x24); put(static_cast<u8>(12 + 4 * (args - 1))); } // copy the args
    put(0x8b); put(0x4c); put(0x24); put(static_cast<u8>(4 * args));     // MOV ECX, [ESP+4n]
    put(0x8b); put(0x54); put(0x24); put(static_cast<u8>(4 * args + 4)); // MOV EDX, [ESP+4n+4]
    put(0xb8); put32(target); put(0xff); put(0xd0);         // CALL the original (it pops the args)
    put(0x60);                                              // PUSHAD
    put(0x8d); put(0x5c); put(0x24); put(0x20);             // LEA EBX, [ESP+0x20]  (saved ECX, EDX, return, args)
    put(0x53);                                              // PUSH EBX
    put(0xff); put(0x74); put(0x24); put(0x20);             // PUSH [ESP+0x20]      (EAX: the result)
    put(0x68); put32(tag);                                  // PUSH tag
    put(0xb8); put32(reinterpret_cast<u32>(&call_record)); put(0xff); put(0xd0);
    put(0x83); put(0xc4); put(0x0c);                        // ADD ESP, 12
    put(0x61);                                              // POPAD
    put(0x83); put(0xc4); put(0x08);                        // ADD ESP, 8
    if (args) { put(0xc2); put(static_cast<u8>(4 * args)); put(0); } else put(0xc3);
    u32 old = 0;
    if (!VirtualProtect(t, 96, 0x40, &old) || !VirtualProtect(site, 5, 0x40, &old)) return false;
    const u32 jump = reinterpret_cast<u32>(t) - reinterpret_cast<u32>(site + 5);
    for (int i = 0; i < 4; ++i) site[1 + i] = static_cast<u8>(jump >> (8 * i));
    VirtualProtect(site, 5, old, &old);
    return true;
}

// A pre-hook on a function reached through a pointer: the MOV that loads the pointer (its
// immediate at imm_va, already relocated) is given a trampoline that records and jumps on,
// and so is the pointer itself (slot_va) when it already holds the function.
bool install_pointer_hook(u8* base, u32 imm_va, u32 slot_va, PreTag tag, u8* t) {
    u8* imm = base + (imm_va - 0x10000000u);
    u8* slot = base + (slot_va - 0x10000000u);
    u32 target = 0;
    for (int i = 0; i < 4; ++i) target |= static_cast<u32>(imm[i]) << (8 * i);
    u32 k = 0;
    const auto put = [&](u8 b) { t[k++] = b; };
    const auto put32 = [&](u32 v) { for (int i = 0; i < 4; ++i) put(static_cast<u8>(v >> (8 * i))); };
    put(0x60);                                              // PUSHAD
    put(0x54);                                              // PUSH ESP (the PUSHAD block)
    put(0x68); put32(tag);                                  // PUSH tag
    put(0xb8); put32(reinterpret_cast<u32>(&pre_record)); put(0xff); put(0xd0);
    put(0x83); put(0xc4); put(0x08);                        // ADD ESP, 8
    put(0x61);                                              // POPAD
    put(0x68); put32(target); put(0xc3);                    // PUSH the original; RET
    u32 old = 0;
    if (!VirtualProtect(t, 32, 0x40, &old) || !VirtualProtect(imm, 4, 0x40, &old)) return false;
    const u32 hook = reinterpret_cast<u32>(t);
    for (int i = 0; i < 4; ++i) imm[i] = static_cast<u8>(hook >> (8 * i));
    VirtualProtect(imm, 4, old, &old);
    u32 live = 0;
    for (int i = 0; i < 4; ++i) live |= static_cast<u32>(slot[i]) << (8 * i);
    if (live == target)
        for (int i = 0; i < 4; ++i) slot[i] = static_cast<u8>(hook >> (8 * i));
    return true;
}

// MW2_CIF_SOUND_REQUESTS=1, with MW2_CIF_SOUND: a "req" line in the sound log for every
// FUN_100316e0 call from FUN_10031890 (0x100318bf: the positional and direct sounds) and
// FUN_10031960 (0x10031989: the cockpit sounds) with its result. The sound log otherwise holds
// only the samples that got a channel, not the requests the full pool refused.
void install_sound_requests() {
    char flag[8];
    u8* base = const_cast<u8*>(mw2_base());
    if (!g_sound || !base) return;
    // MW2_CIF_STATIC=1: also the contacts of movers 1..8 from FUN_100196a0's first
    // FUN_1000bd50 call (0x10019d95), as "static" lines in the sound log.
    if (GetEnvironmentVariableA("MW2_CIF_STATIC", flag, sizeof flag) - 1 < sizeof flag - 1)
        (void)install_call_hook(base, 0x10019d95, 7, kCallStatic, g_call_trampolines[18]);
    if (!(GetEnvironmentVariableA("MW2_CIF_SOUND_REQUESTS", flag, sizeof flag) - 1 < sizeof flag - 1)) return;
    const bool positional = install_call_hook(base, 0x100318bf, 8, kCallSound, g_call_trampolines[16]);
    const bool cockpit = install_call_hook(base, 0x10031989, 8, kCallSound, g_call_trampolines[17]);
    char line[80]; u32 n = 0;
    append(line, n, sizeof line, "snd requests positional=");
    append_u(line, n, sizeof line, positional);
    append(line, n, sizeof line, " cockpit=");
    append_u(line, n, sizeof line, cockpit);
    sound_write(line, n);
}

void install_rng_trace() {
    char path[260];
    if (g_rng || !(GetEnvironmentVariableA("MW2_CIF_RNG", path, sizeof path) - 1 < sizeof path - 1)) return;
    u8* base = const_cast<u8*>(mw2_base());
    if (!base) return;
    u8* entry = base + (0x1003b6f0u - 0x10000000u);
    static const u8 expected[8] = {0x56, 0x57, 0x8b, 0x3d, 0x14, 0xdc, 0x18, 0x10};
    const u32 cursor = reinterpret_cast<u32>(base) + (0x1018dc14u - 0x10000000u);
    for (u32 k = 0; k < 8; ++k) {  // The relocated MOV operand, then the rest of the prologue.
        const u8 want = k >= 4 ? static_cast<u8>(cursor >> (8 * (k - 4))) : expected[k];
        if (entry[k] != want) return;
    }
    g_rng = CreateFileA(path, 0x40000000u, 1, nullptr, 2, 0x80, nullptr);
    if (g_rng == reinterpret_cast<void*>(-1)) { g_rng = nullptr; return; }
    u8* t = g_rng_trampoline; u32 k = 0;
    const auto put = [&](u8 b) { t[k++] = b; };
    const auto put32 = [&](u32 v) { for (int i = 0; i < 4; ++i) put(static_cast<u8>(v >> (8 * i))); };
    put(0x60);                                  // PUSHAD
    put(0xff); put(0x74); put(0x24); put(0x04); // PUSH [ESP+4]        (ESI as pushed)
    put(0x51);                                  // PUSH ECX            (bound)
    put(0xff); put(0x74); put(0x24); put(0x28); // PUSH [ESP+0x28]     (return address)
    put(0xb8); put32(reinterpret_cast<u32>(&rng_record)); // MOV EAX, rng_record
    put(0xff); put(0xd0);                       // CALL EAX
    put(0x83); put(0xc4); put(0x0c);            // ADD ESP, 12
    put(0x61);                                  // POPAD
    for (u32 i = 0; i < 8; ++i) put(entry[i]);  // PUSH ESI; PUSH EDI; MOV EDI, [cursor]
    put(0x68); put32(reinterpret_cast<u32>(entry + 8)); // PUSH 0x1003b6f8
    put(0xc3);                                  // RET
    u32 old = 0;
    if (!VirtualProtect(g_rng_trampoline, sizeof g_rng_trampoline, 0x40 /*PAGE_EXECUTE_READWRITE*/, &old)) return;
    if (!VirtualProtect(entry, 8, 0x40, &old)) return;
    const u32 jump = reinterpret_cast<u32>(g_rng_trampoline) - reinterpret_cast<u32>(entry + 5);
    entry[0] = 0xe9;
    for (int i = 0; i < 4; ++i) entry[1 + i] = static_cast<u8>(jump >> (8 * i));
    entry[5] = entry[6] = entry[7] = 0x90;
    VirtualProtect(entry, 8, old, &old);
    (void)install_call_hook(base, 0x100205bf, 3, kCallSide, g_call_trampolines[0]);
    (void)install_call_hook(base, 0x10023514, 0, kCallLine, g_call_trampolines[1]);
    // MW2_CIF_GROUND=1: also each mover's ground selection in FUN_100196a0.
    char flag[8];
    if (GetEnvironmentVariableA("MW2_CIF_GROUND", flag, sizeof flag) - 1 < sizeof flag - 1) {
        (void)install_call_hook(base, 0x10019ee3, 3, kCallGround, g_call_trampolines[2]);
        (void)install_call_hook(base, 0x1001a16f, 3, kCallGround, g_call_trampolines[3]);
    }
    // MW2_CIF_THROTTLE=1: the state-5 throttle pick (FUN_10013950 at 0x1001368d).
    if (GetEnvironmentVariableA("MW2_CIF_THROTTLE", flag, sizeof flag) - 1 < sizeof flag - 1)
        (void)install_call_hook(base, 0x1001368d, 1, kCallThrottle, g_call_trampolines[4]);
    // MW2_CIF_TRANSITION=1: every call of FUN_10014290, the AI state transition.
    if (GetEnvironmentVariableA("MW2_CIF_TRANSITION", flag, sizeof flag) - 1 < sizeof flag - 1) {
        static const u32 sites[9] = {0x1001237c, 0x10012b0f, 0x10012b24, 0x100137ea, 0x100141e7,
                                     0x100147d8, 0x10014eb4, 0x10014faf, 0x1001f4b2};
        u32 mask = 0;  // A hex mask of the sites, 1 for all.
        for (const char* c = flag; *c; ++c)
            mask = mask * 16 + static_cast<u32>(*c <= '9' ? *c - '0' : (*c | 0x20) - 'a' + 10);
        if (mask == 1) mask = 0x1ff;
        for (u32 k = 0; k < 9; ++k)
            if (mask & (1u << k))
                (void)install_call_hook(base, sites[k], 2, kCallTransition, g_call_trampolines[5 + k]);
    }
    // MW2_CIF_SHOTS=1: each projectile's launch (FUN_10042310 in FUN_10041510), each mech hit's
    // victim (FUN_100145a0) and each projectile's end (FUN_10043310, before it clears the record).
    if (GetEnvironmentVariableA("MW2_CIF_SHOTS", flag, sizeof flag) - 1 < sizeof flag - 1) {
        (void)install_call_hook(base, 0x10041763, 4, kCallShot, g_call_trampolines[14]);
        (void)install_call_hook(base, 0x10042e18, 0, kCallMechHit, g_call_trampolines[15]);
        (void)install_pre_hook(base, 0x10042f76, kPreEnd, g_pre_trampolines[0]);
        (void)install_pre_hook(base, 0x10042fad, kPreEnd, g_pre_trampolines[1]);
    }
    // MW2_CIF_EFFECTS=1: every FUN_100433b0 call (the twelve sites), before the spawn.
    if (GetEnvironmentVariableA("MW2_CIF_EFFECTS", flag, sizeof flag) - 1 < sizeof flag - 1) {
        static const u32 sites[12] = {0x1000cb91, 0x10015a8b, 0x10016fd9, 0x1001c213, 0x1001c296, 0x1001c2ad,
                                      0x10043399, 0x10043b36, 0x1004440d, 0x10044437, 0x1004445c, 0x1004484e};
        for (u32 k = 0; k < 12; ++k) (void)install_pre_hook(base, sites[k], kPreEffect, g_pre_trampolines[2 + k]);
    }
    // MW2_CIF_FACES=1, with MW2_CIF_PRIMS and MW2_CIF_PRIMS_FRAME: the logged frame also lists
    // every face the attribute map FUN_1002a0c0 is given ("remap") and every polygon the
    // dispatcher FUN_10026b30 draws ("face", before its primitives). The world reaches both
    // through the pointers 0x10182548 / 0x1018254c that 0x100046c6 and 0x100046d0 load.
    if (GetEnvironmentVariableA("MW2_CIF_FACES", flag, sizeof flag) - 1 < sizeof flag - 1) {
        (void)install_pointer_hook(base, 0x100046c6 + 6, 0x10182548, kPreRemap, g_pre_trampolines[14]);
        (void)install_pointer_hook(base, 0x100046d0 + 6, 0x1018254c, kPreFace, g_pre_trampolines[15]);
    }
}

// ---- Pixel formats ----------------------------------------------------------
struct Rgb { i32 r, g, b; };  // 0..255

Rgb unpack(u16 p, u32 format) {
    if (format == 4) {  // 5:6:5
        return {((p >> 11) & 31) * 255 / 31, ((p >> 5) & 63) * 255 / 63, (p & 31) * 255 / 31};
    }
    return {((p >> 10) & 31) * 255 / 31, ((p >> 5) & 31) * 255 / 31, (p & 31) * 255 / 31};
}
u16 pack(Rgb c, u32 format) {
    auto clamp = [](i32 v) { return v < 0 ? 0 : (v > 255 ? 255 : v); };
    const u32 r = static_cast<u32>(clamp(c.r)), g = static_cast<u32>(clamp(c.g)), b = static_cast<u32>(clamp(c.b));
    if (format == 4) return static_cast<u16>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
    return static_cast<u16>(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}
Rgb unpack_color(u32 c) { return {static_cast<i32>(c & 255), static_cast<i32>((c >> 8) & 255), static_cast<i32>((c >> 16) & 255)}; }

// ---- Surface ----------------------------------------------------------------
struct Target {
    u16* base; i32 pitch; u32 format;
    i32 x0, y0, x1, y1;  // inclusive clip
    // The viewport's corner. C3D_ERS_SURF_VPORT is the origin of the vertex coordinates as well as
    // their clip: MW2 submits an instrument view (the target camera, FUN_1001bfe0) relative to its
    // pane, whose camera viewport FUN_1002a7a0 sets to 0, 0, w, h, with the pane's rectangle as
    // the viewport and the draw pointer still at the frame.
    float ox, oy;
};
bool target(Target& t) {
    const auto& s = g_context.state;
    t.base = reinterpret_cast<u16*>(s[kDrawPtr]);
    t.pitch = static_cast<i32>(s[kDrawPitch]);
    t.format = s[kDrawFormat];
    if (!t.base || t.pitch <= 0) return false;
    const i32 a = g_context.clip_top, b = g_context.clip_bottom;
    const i32 c = g_context.clip_left, d = g_context.clip_right;
    t.y0 = a < b ? a : b; t.y1 = a < b ? b : a;
    t.x0 = c < d ? c : d; t.x1 = c < d ? d : c;
    t.ox = static_cast<float>(t.x0); t.oy = static_cast<float>(t.y0);
    if (t.x0 < 0) t.x0 = 0;
    if (t.y0 < 0) t.y0 = 0;
    if (t.x1 > 1023) t.x1 = 1023;
    if (t.y1 > 767) t.y1 = 767;
    return t.x0 <= t.x1 && t.y0 <= t.y1;
}

i32 floor_i(float v) { i32 i = static_cast<i32>(v); return (static_cast<float>(i) > v) ? i - 1 : i; }
i32 ceil_i(float v) { i32 i = static_cast<i32>(v); return (static_cast<float>(i) < v) ? i + 1 : i; }

// ---- Triangle rasteriser ----------------------------------------------------
void draw_triangle(const Target& t, const Vertex& v0, const Vertex& v1, const Vertex& v2) {
    const auto& s = g_context.state;
    const float area = (v1.x - v0.x) * (v2.y - v0.y) - (v2.x - v0.x) * (v1.y - v0.y);
    if (area == 0.0f || area != area) return;
    float minx = v0.x, maxx = v0.x, miny = v0.y, maxy = v0.y;
    const Vertex* others[2] = {&v1, &v2};
    for (const Vertex* v : others) {
        if (v->x < minx) minx = v->x;
        if (v->x > maxx) maxx = v->x;
        if (v->y < miny) miny = v->y;
        if (v->y > maxy) maxy = v->y;
    }
    i32 x0 = ceil_i(minx - 0.5f), x1 = floor_i(maxx - 0.5f);
    i32 y0 = ceil_i(miny - 0.5f), y1 = floor_i(maxy - 0.5f);
    if (x0 < t.x0) x0 = t.x0;
    if (y0 < t.y0) y0 = t.y0;
    if (x1 > t.x1) x1 = t.x1;
    if (y1 > t.y1) y1 = t.y1;
    if (x0 > x1 || y0 > y1) return;
    ++g_frame_tris;
    ++g_total_tris;

    const bool textured = s[kTexEnable] != 0 && s[kTexSelect] != 0 && s[kTexSelect] <= kMaxTextures &&
                          g_textures[s[kTexSelect] - 1].used;
    const TexMap* tex = textured ? &g_textures[s[kTexSelect] - 1].map : nullptr;
    const bool* level565 = textured ? g_textures[s[kTexSelect] - 1].rgb565 : nullptr;
    const u16* texels = tex ? static_cast<const u16*>(tex->levels[0]) : nullptr;
    const u32 tw_log = tex ? tex->log2_width : 0, th_log = tex ? tex->log2_height : 0;
    const i32 tw = 1 << tw_log, th = 1 << th_log;
    const bool perspective = s[kPerspective] != 0;
    const bool lit = s[kTexLight] != 0;
    // State 10 (the reference driver's 0x10007400): 1 enables the chroma key; 2 and 3
    // turn it off and enable the texel alpha. MW2 uses 3 for its transparent textures,
    // whose clear texels have alpha bit 0 (their chroma key, white, never matches).
    const bool keyed = s[kTexOp] == 1;
    const bool alpha_masked = s[kTexOp] == 2 || s[kTexOp] == 3;
    // State 9: the driver's table at 0x100073dc gives (min, mag) filters per value:
    // 0 (point, point), 1/2 (2x2, 2x2), 3 (mip, point), 4 (mip, 2x2), 5 (mip trilinear,
    // 2x2), 6 (2x2, point). MW2 sets 4 at start and 0/1/2 from its filter option.
    const u32 filter = s[kTexFilter];
    const bool mag_bilinear = filter == 1 || filter == 2 || filter == 4 || filter == 5;
    const bool min_bilinear = filter != 0 && filter != 3;
    const bool mipmap = tex && tex->mipmapped && (filter == 3 || filter == 4 || filter == 5);
    const u32 shade = s[kShadeMode];
    const Rgb solid = unpack_color(s[kSolidColor]);
    const u16 key565 = !tex ? 0 : pack(unpack_color(tex->chroma_key), 4);
    const u16 key555 = !tex ? 0 : static_cast<u16>(pack(unpack_color(tex->chroma_key), 3) & 0x7fff);

    const float inv = 1.0f / area;
    const float dw0 = (v1.y - v2.y) * inv, dw1 = (v2.y - v0.y) * inv;  // per +1 in x
    const float ew0 = (v2.x - v1.x) * inv, ew1 = (v0.x - v2.x) * inv;  // per +1 in y
    // Barycentric weights as edge functions of the pixel centre.
    for (i32 y = y0; y <= y1; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        u16* row = t.base + y * t.pitch;
        for (i32 x = x0; x <= x1; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            float w0 = (v1.x - px) * (v2.y - py) - (v2.x - px) * (v1.y - py);
            float w1 = (v2.x - px) * (v0.y - py) - (v0.x - px) * (v2.y - py);
            float w2 = (v0.x - px) * (v1.y - py) - (v1.x - px) * (v0.y - py);
            w0 *= inv; w1 *= inv; w2 *= inv;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            Rgb c;
            if (shade == 3) {
                c = {static_cast<i32>(w0 * v0.r + w1 * v1.r + w2 * v2.r),
                     static_cast<i32>(w0 * v0.g + w1 * v1.g + w2 * v2.g),
                     static_cast<i32>(w0 * v0.b + w1 * v1.b + w2 * v2.b)};
            } else if (shade == 2) {
                c = {static_cast<i32>(v0.r), static_cast<i32>(v0.g), static_cast<i32>(v0.b)};
            } else {
                c = solid;
            }
            if (tex && texels) {
                const auto coords = [&](float a, float b, float& u, float& v) {
                    const float c0 = w0 + dw0 * a + ew0 * b, c1 = w1 + dw1 * a + ew1 * b, c2 = 1.0f - c0 - c1;
                    u = c0 * v0.s + c1 * v1.s + c2 * v2.s;
                    v = c0 * v0.t + c1 * v1.t + c2 * v2.t;
                    if (perspective) {
                        const float q = c0 * v0.w + c1 * v1.w + c2 * v2.w;
                        if (q != 0.0f) { u /= q; v /= q; }
                    }
                };
                float u, v, ux, vx, uy, vy;
                coords(0.0f, 0.0f, u, v);
                coords(1.0f, 0.0f, ux, vx);
                coords(0.0f, 1.0f, uy, vy);
                // Texels per pixel along the larger screen axis selects magnification,
                // minification and (with mipmaps) the level.
                const float fx = (ux - u) * (ux - u) * static_cast<float>(tw * tw) + (vx - v) * (vx - v) * static_cast<float>(th * th);
                const float fy = (uy - u) * (uy - u) * static_cast<float>(tw * tw) + (vy - v) * (vy - v) * static_cast<float>(th * th);
                const float footprint = fx > fy ? fx : fy;
                u32 level = 0;
                if (mipmap) {
                    for (float f = footprint; f >= 4.0f && level + 1 < 11 && tex->levels[level + 1] &&
                         (tw_log > level + 1 || th_log > level + 1); f *= 0.25f)
                        ++level;
                }
                const u32 lw_log = tw_log > level ? tw_log - level : 0, lh_log = th_log > level ? th_log - level : 0;
                const u16* map = static_cast<const u16*>(tex->levels[level]);
                const i32 lw = 1 << lw_log, lh = 1 << lh_log;
                const bool bilinear = footprint <= 1.0f ? mag_bilinear : min_bilinear;
                const bool texture565 = level565 && level565[level];
                const u32 fmt = tex->format == 4 || texture565 ? 4 : 3;
                const u16 key = texture565 ? key565 : key555;
                const u16 key_mask = texture565 ? 0xffff : 0x7fff;
                const auto fetch = [&](i32 x, i32 y) { return map[((y & (lh - 1)) << lw_log) + (x & (lw - 1))]; };
                const auto clear = [&](u16 texel) {
                    if (keyed) return (texel & key_mask) == key;
                    if (alpha_masked) return (texture565 ? (texel >> 5) & 1 : texel >> 15) == 0;
                    return false;
                };
                Rgb tc;
                if (!bilinear) {
                    const u16 texel = fetch(floor_i(u * static_cast<float>(lw)), floor_i(v * static_cast<float>(lh)));
                    if (clear(texel)) continue;
                    tc = unpack(texel, fmt);
                } else {
                    const float su = u * static_cast<float>(lw) - 0.5f, sv = v * static_cast<float>(lh) - 0.5f;
                    const i32 bx = floor_i(su), by = floor_i(sv);
                    const float ax = su - static_cast<float>(bx), ay = sv - static_cast<float>(by);
                    const u16 q[4] = {fetch(bx, by), fetch(bx + 1, by), fetch(bx, by + 1), fetch(bx + 1, by + 1)};
                    const float wq[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
                    // A clear texel drops out of the blend; the pixel is clear when the
                    // nearest texel is.
                    const u32 nearest = (ax < 0.5f ? 0u : 1u) + (ay < 0.5f ? 0u : 2u);
                    if (clear(q[nearest])) continue;
                    float r = 0, g = 0, b = 0, total = 0;
                    for (u32 k = 0; k < 4; ++k) {
                        if (clear(q[k])) continue;
                        const Rgb e = unpack(q[k], fmt);
                        r += wq[k] * static_cast<float>(e.r); g += wq[k] * static_cast<float>(e.g);
                        b += wq[k] * static_cast<float>(e.b); total += wq[k];
                    }
                    tc = {static_cast<i32>(r / total), static_cast<i32>(g / total), static_cast<i32>(b / total)};
                }
                c = lit ? Rgb{tc.r * c.r / 255, tc.g * c.g / 255, tc.b * c.b / 255} : tc;
            }
            row[x] = pack(c, t.format);
        }
    }
}

void draw_line(const Target& t, const Vertex& a, const Vertex& b) {
    const auto& s = g_context.state;
    const Rgb c = s[kShadeMode] >= 2 ? Rgb{static_cast<i32>(a.r), static_cast<i32>(a.g), static_cast<i32>(a.b)}
                                     : unpack_color(s[kSolidColor]);
    const u16 p = pack(c, t.format);
    i32 x = floor_i(a.x), y = floor_i(a.y);
    const i32 xe = floor_i(b.x), ye = floor_i(b.y);
    const i32 dx = xe > x ? xe - x : x - xe, dy = ye > y ? ye - y : y - ye;
    const i32 sx = x < xe ? 1 : -1, sy = y < ye ? 1 : -1;
    i32 err = dx - dy;
    ++g_frame_lines;
    for (i32 guard = 0; guard <= dx + dy; ++guard) {  // Bresenham visits at most dx + dy + 1 pixels.
        if (x >= t.x0 && x <= t.x1 && y >= t.y0 && y <= t.y1) t.base[y * t.pitch + x] = p;
        if (x == xe && y == ye) break;
        const i32 e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 < dx) { err += dx; y += sy; }
    }
}

void draw_point(const Target& t, const Vertex& a) {
    const i32 x = floor_i(a.x), y = floor_i(a.y);
    if (x >= t.x0 && x <= t.x1 && y >= t.y0 && y <= t.y1)
        t.base[y * t.pitch + x] = pack(unpack_color(g_context.state[kSolidColor]), t.format);
}

// MW2_CIF_PRIMS=<file> with MW2_CIF_PRIMS_FRAME=<n>: every primitive call of frame n, in
// submission order: type, strip, count, texture enable / select, shade mode and up to eight
// vertices as x,y:r,g,b.
template<typename Fetch>
void log_primitives(Fetch fetch, u32 count, bool strip) {
    if (!g_prims || g_frame != g_prims_frame) return;
    const auto& s = g_context.state;
    char line[512]; u32 n = 0;
    append(line, n, sizeof line, "prim type=");
    append_u(line, n, sizeof line, s[kPrimType]);
    append(line, n, sizeof line, strip ? " strip" : " list");
    append(line, n, sizeof line, " n=");
    append_u(line, n, sizeof line, count);
    append(line, n, sizeof line, " tex=");
    append_u(line, n, sizeof line, s[kTexEnable]);
    append(line, n, sizeof line, "/");
    append_u(line, n, sizeof line, s[kTexSelect]);
    append(line, n, sizeof line, " shade=");
    append_u(line, n, sizeof line, s[kShadeMode]);
    if (s[kTexEnable] && s[kTexSelect] && s[kTexSelect] <= kMaxTextures && g_textures[s[kTexSelect] - 1].used) {
        // The texture as WxH#FNV-1a of its level-0 texels as 5:5:5 RGB without the alpha bit
        // (one CEL's pixels, FUN_1002bd20; a level converted to 5:6:5 hashes the same).
        const auto& slot = g_textures[s[kTexSelect] - 1];
        const TexMap& map = slot.map;
        const u32 w = 1u << map.log2_width, h = 1u << map.log2_height;
        const u16* texels = static_cast<const u16*>(map.levels[0]);
        u32 hash = 2166136261u;
        for (u32 k = 0; texels && k < w * h; ++k) {
            const u16 t = texels[k];
            const u16 c = slot.rgb565[0] ? static_cast<u16>(((t >> 11) << 10) | (((t >> 6) & 31) << 5) | (t & 31))
                                         : static_cast<u16>(t & 0x7fff);
            hash = (hash ^ (c & 0xff)) * 16777619u;
            hash = (hash ^ (c >> 8)) * 16777619u;
        }
        append(line, n, sizeof line, " t=");
        append_u(line, n, sizeof line, w);
        append(line, n, sizeof line, "x");
        append_u(line, n, sizeof line, h);
        append(line, n, sizeof line, "#");
        append_u(line, n, sizeof line, hash, 16);
    }
    for (u32 i = 0; i < count && i < 8; ++i) {
        const Vertex& v = fetch(i);
        append(line, n, sizeof line, " ");
        append_i(line, n, sizeof line, static_cast<i32>(v.x));
        append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(v.y));
        append(line, n, sizeof line, ":");
        append_i(line, n, sizeof line, static_cast<i32>(v.r));
        append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(v.g));
        append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, static_cast<i32>(v.b));
    }
    u32 written = 0;
    WriteFile(g_prims, line, n, &written, nullptr);
    WriteFile(g_prims, "\n", 1, &written, nullptr);
}

template<typename Fetch>
void draw_primitives(Fetch submitted, u32 count, bool strip) {
    log_primitives(submitted, count, strip);
    Target t;
    if (!target(t)) return;
    const auto fetch = [&](u32 i) { Vertex v = submitted(i); v.x += t.ox; v.y += t.oy; return v; };
    const u32 prim = g_context.state[kPrimType];
    if (prim == kTri) {
        if (strip) {
            for (u32 i = 2; i < count; ++i) draw_triangle(t, fetch(i - 2), fetch(i - 1), fetch(i));
        } else {
            for (u32 i = 0; i + 2 < count; i += 3) draw_triangle(t, fetch(i), fetch(i + 1), fetch(i + 2));
        }
    } else if (prim == kQuad || prim == kRect) {
        for (u32 i = 0; i + 3 < count; i += 4) {
            draw_triangle(t, fetch(i), fetch(i + 1), fetch(i + 2));
            draw_triangle(t, fetch(i), fetch(i + 2), fetch(i + 3));
        }
    } else if (prim == kLine) {
        if (strip) {
            for (u32 i = 1; i < count; ++i) draw_line(t, fetch(i - 1), fetch(i));
        } else {
            for (u32 i = 0; i + 1 < count; i += 2) draw_line(t, fetch(i), fetch(i + 1));
        }
    } else {
        for (u32 i = 0; i < count; ++i) draw_point(t, fetch(i));
    }
}

// ---- Frame dump (3D layer at RenderEnd) -------------------------------------
void dump_frame() {
    Target t;
    if (!g_dump_dir[0] || !target(t)) return;
    if (g_frame < g_dump_first || (g_frame - g_dump_first) % g_dump_every != 0) return;
    char path[320]; u32 n = 0;
    append(path, n, sizeof path, g_dump_dir);
    append(path, n, sizeof path, "\\cif_frame_");
    append_u(path, n, sizeof path, g_frame, 10, 6);
    append(path, n, sizeof path, ".bmp");
    void* f = CreateFileA(path, 0x40000000u, 1, nullptr, 2, 0x80, nullptr);
    if (f == reinterpret_cast<void*>(-1)) return;
    constexpr i32 W = 640, H = 480;
    u8 header[54] = {};
    auto put32 = [&](u32 off, u32 v) { for (u32 i = 0; i < 4; ++i) header[off + i] = static_cast<u8>(v >> (8 * i)); };
    header[0] = 'B'; header[1] = 'M';
    put32(2, 54 + W * H * 3); put32(10, 54); put32(14, 40); put32(18, W); put32(22, H);
    header[26] = 1; header[28] = 24;
    u32 written = 0;
    WriteFile(f, header, sizeof header, &written, nullptr);
    static u8 row[W * 3];
    for (i32 y = H - 1; y >= 0; --y) {
        const u16* src = t.base + y * t.pitch;
        for (i32 x = 0; x < W; ++x) {
            const Rgb c = unpack(src[x], t.format);
            row[x * 3] = static_cast<u8>(c.b); row[x * 3 + 1] = static_cast<u8>(c.g); row[x * 3 + 2] = static_cast<u8>(c.r);
        }
        WriteFile(f, row, sizeof row, &written, nullptr);
    }
    CloseHandle(f);
}

void log_state(u32 id, u32 value) {
    if (!g_log || g_frame > 3) return;
    char line[96]; u32 n = 0;
    append(line, n, sizeof line, "state ");
    append_u(line, n, sizeof line, id);
    append(line, n, sizeof line, " = 0x");
    append_u(line, n, sizeof line, value, 16);
    log_line(line);
}

}  // namespace

// ---- Exports (stdcall; names match MW2.DLL's import table) ------------------
extern "C" {

int mw2_apply_compat();
int mw2_in_565_surface(const void* p);

i32 __stdcall DllMain(void*, u32 reason, void*) {
    if (reason == 1 /*DLL_PROCESS_ATTACH*/) {
        mw2_apply_compat();
        install_rng_trace();
    }
    return 1;
}

u32 __stdcall ATI3DCIF_Init() {
    if (!g_initialised) {
        read_environment();
        install_sound_log();
        install_sound_requests();
        g_initialised = true;
        log_line("ATI3DCIF_Init (clean-room software shim)");
    }
    return 0;
}

u32 __stdcall ATI3DCIF_Term() {
    char line[96]; u32 n = 0;
    append(line, n, sizeof line, "ATI3DCIF_Term frames=");
    append_u(line, n, sizeof line, g_frame);
    append(line, n, sizeof line, " triangles=");
    append_u(line, n, sizeof line, g_total_tris);
    log_line(line);
    probe_term();
    rng_flush();
    if (g_log) { CloseHandle(g_log); g_log = nullptr; }
    g_initialised = false;
    return 0;
}

void* __stdcall ATI3DCIF_ContextCreate() {
    if (g_context_live) return nullptr;
    for (u32& v : g_context.state) v = 0;
    g_context.clip_top = 0; g_context.clip_left = 0; g_context.clip_bottom = 479; g_context.clip_right = 639;
    g_context_live = true;
    log_line("ContextCreate");
    return &g_context;
}

u32 __stdcall ATI3DCIF_ContextDestroy(void* context) {
    if (context != &g_context) return 1;
    g_context_live = false;
    log_line("ContextDestroy");
    return 0;
}

u32 __stdcall ATI3DCIF_ContextSetState(void* context, u32 id, const void* data) {
    if (context != &g_context || !data || id >= kStateCount) return 1;
    if (id == kViewport) {
        const i32* r = static_cast<const i32*>(data);
        g_context.clip_top = r[0]; g_context.clip_left = r[1];
        g_context.clip_bottom = r[2]; g_context.clip_right = r[3];
        g_context.state[id] = 1;
    } else {
        g_context.state[id] = *static_cast<const u32*>(data);
    }
    log_state(id, g_context.state[id]);
    if (g_prims && g_frame == g_prims_frame) { // Among the frame's primitives, in order.
        char line[160]; u32 n = 0;
        append(line, n, sizeof line, "state ");
        append_u(line, n, sizeof line, id);
        append(line, n, sizeof line, " = 0x");
        append_u(line, n, sizeof line, g_context.state[id], 16);
        if (id == kViewport) {
            append(line, n, sizeof line, " rect=");
            append_i(line, n, sizeof line, g_context.clip_top); append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, g_context.clip_left); append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, g_context.clip_bottom); append(line, n, sizeof line, ",");
            append_i(line, n, sizeof line, g_context.clip_right);
        }
        u32 written = 0;
        WriteFile(g_prims, line, n, &written, nullptr);
        WriteFile(g_prims, "\n", 1, &written, nullptr);
    }
    ++g_frame_calls;
    return 0;
}

u32 __stdcall ATI3DCIF_RenderBegin(void* context) {
    if (context != &g_context) return 1;
    g_frame_tris = g_frame_lines = g_frame_calls = 0;
    if (g_prims && g_frame == g_prims_frame) { // What the frame starts with: surface and viewport.
        char line[160]; u32 n = 0;
        append(line, n, sizeof line, "begin ptr=0x");
        append_u(line, n, sizeof line, g_context.state[kDrawPtr], 16);
        append(line, n, sizeof line, " pitch=");
        append_u(line, n, sizeof line, g_context.state[kDrawPitch]);
        append(line, n, sizeof line, " viewport=");
        append_i(line, n, sizeof line, g_context.clip_top); append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, g_context.clip_left); append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, g_context.clip_bottom); append(line, n, sizeof line, ",");
        append_i(line, n, sizeof line, g_context.clip_right);
        u32 written = 0;
        WriteFile(g_prims, line, n, &written, nullptr);
        WriteFile(g_prims, "\n", 1, &written, nullptr);
    }
    return 0;
}

u32 __stdcall ATI3DCIF_RenderEnd() {
    if (g_log && (g_frame < 5 || g_frame % 100 == 0)) {
        char line[160]; u32 n = 0;
        append(line, n, sizeof line, "frame ");
        append_u(line, n, sizeof line, g_frame);
        append(line, n, sizeof line, " tris=");
        append_u(line, n, sizeof line, g_frame_tris);
        append(line, n, sizeof line, " lines=");
        append_u(line, n, sizeof line, g_frame_lines);
        append(line, n, sizeof line, " states=");
        append_u(line, n, sizeof line, g_frame_calls);
        append(line, n, sizeof line, " surface=0x");
        append_u(line, n, sizeof line, g_context.state[kDrawPtr], 16);
        append(line, n, sizeof line, " pitch=");
        append_u(line, n, sizeof line, g_context.state[kDrawPitch]);
        append(line, n, sizeof line, " fmt=");
        append_u(line, n, sizeof line, g_context.state[kDrawFormat]);
        append(line, n, sizeof line, " tick=");
        append_u(line, n, sizeof line, GetTickCount());
        log_line(line);
    }
    dump_frame();
    probe_frame();
    rng_flush();
    if (g_sound && g_frame == 0) {
        const u8* base = mw2_base();
        char line[64]; u32 n = 0;
        append(line, n, sizeof line, "snd frame0 tick=");
        append_i(line, n, sizeof line, base ? mw2_i32(base, 0x1017ef94) : 0);
        sound_write(line, n);
    }
    ++g_frame;
    return 0;
}

u32 __stdcall ATI3DCIF_TextureReg(const TexMap* map, u32* handle) {
    if (!map || !handle || map->size < sizeof(TexMap)) return 1;
    for (u32 i = 0; i < kMaxTextures; ++i) {
        if (!g_textures[i].used) {
            g_textures[i].used = true;
            g_textures[i].map = *map;
            for (u32 l = 0; l < 11; ++l)
                g_textures[i].rgb565[l] = map->format == 3 && map->levels[l] && mw2_in_565_surface(map->levels[l]) != 0;
            *handle = i + 1;
            if (g_log && g_frame < 2) {
                char line[128]; u32 n = 0;
                append(line, n, sizeof line, "TextureReg #");
                append_u(line, n, sizeof line, i + 1);
                append(line, n, sizeof line, " log2=");
                append_u(line, n, sizeof line, map->log2_width);
                append(line, n, sizeof line, "x");
                append_u(line, n, sizeof line, map->log2_height);
                append(line, n, sizeof line, " fmt=");
                append_u(line, n, sizeof line, map->format);
                append(line, n, sizeof line, " mip=");
                append_u(line, n, sizeof line, map->mipmapped);
                append(line, n, sizeof line, " key=0x");
                append_u(line, n, sizeof line, map->chroma_key, 16);
                // Which levels lie inside a converted (5:6:5) DirectDraw surface.
                append(line, n, sizeof line, " in565=");
                for (u32 l = 0; l < 11 && map->levels[l]; ++l)
                    append(line, n, sizeof line, mw2_in_565_surface(map->levels[l]) ? "1" : "0");
                log_line(line);
            }
            return 0;
        }
    }
    return 1;
}

u32 __stdcall ATI3DCIF_TextureUnreg(u32 handle) {
    if (handle == 0 || handle > kMaxTextures || !g_textures[handle - 1].used) return 1;
    g_textures[handle - 1].used = false;
    return 0;
}

u32 __stdcall ATI3DCIF_RenderPrimList(const Vertex* const* list, u32 count) {
    if (!list) return 1;
    draw_primitives([list](u32 i) -> const Vertex& { return *list[i]; }, count, false);
    return 0;
}

u32 __stdcall ATI3DCIF_RenderPrimStrip(const Vertex* strip, u32 count) {
    if (!strip) return 1;
    draw_primitives([strip](u32 i) -> const Vertex& { return strip[i]; }, count, true);
    return 0;
}

}  // extern "C"
