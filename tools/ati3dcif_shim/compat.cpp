// Wine compatibility fix-up applied by the shim at DLL attach (process memory only;
// no file on disk is modified). Disable with MW2_CIF_NO_COMPAT=1.
//
// WAIL32.DLL registers a 5 ms multimedia timer (timeSetEvent) whose callback can
// return with EBX/ESI/EDI not restored when a nested AIL callback unbalances the
// stack (its epilogue pops the saved registers before `leave`). Windows 95's
// timer dispatcher did not depend on those registers; Wine's does, and faults
// reading [EBX+0x12] right after the callback (observed: read of 0x00000022 in
// winmm's timer thread). The thunk below calls the original callback and
// restores ESP and every callee-saved register itself.
//
// WAIL32 also duplicates its starting (main) thread's handle (0x20001ad8) and its
// waveOut callback (0x20008e6d) SuspendThread()s that thread while it services the
// device. Windows 95 never ran that callback on the main thread; Wine's winmm
// delivers WOM_OPEN synchronously inside waveOutOpen, on the main thread, which then
// suspends itself and the game hangs on the drop screen. The waveOutOpen hook below
// hands every callback message to a dedicated thread instead.
//
// MW2.DLL sets a 16-bit display mode (SetDisplayMode(w, h, 16) at 0x100056c0) and then
// writes 1:5:5:5 pixels without reading the surface masks (its palette is RGB555,
// FUN_1002a860, and it gives ATI3DCIF format 3). ATI's 16-bit mode was 5:5:5; Wine's is
// 5:6:5, which turns the screen green. Hooking DirectDrawCreate, CreateSurface and the
// surface Lock/Unlock methods, a locked 5:6:5 surface is converted to 5:5:5 for the game
// and back on Unlock (lossless for anything written as 5:5:5). Disable with
// MW2_CIF_NO_555=1.
using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned int;
using i32 = int;

extern "C" {
__declspec(dllimport) void* __stdcall GetModuleHandleA(const char*);
__declspec(dllimport) void* __stdcall GetProcAddress(void*, const char*);
__declspec(dllimport) int __stdcall VirtualProtect(void*, u32, u32, u32*);
__declspec(dllimport) u32 __stdcall GetEnvironmentVariableA(const char*, char*, u32);
__declspec(dllimport) void* __stdcall CreateThread(void*, u32, u32(__stdcall*)(void*), void*, u32, u32*);
__declspec(dllimport) void* __stdcall CreateSemaphoreA(void*, int, int, const char*);
__declspec(dllimport) int __stdcall ReleaseSemaphore(void*, int, int*);
__declspec(dllimport) u32 __stdcall WaitForSingleObject(void*, u32);
__declspec(dllimport) void __stdcall InitializeCriticalSection(void*);
__declspec(dllimport) void __stdcall EnterCriticalSection(void*);
__declspec(dllimport) void __stdcall LeaveCriticalSection(void*);

using TimeProc = void(__stdcall*)(u32, u32, u32, u32, u32);
using TimeSetEvent = u32(__stdcall*)(u32, u32, TimeProc, u32, u32);

struct TimerSlot { TimeProc callback; u32 user; };
TimerSlot mw2_timer_slots[16];
TimeSetEvent mw2_real_time_set_event = nullptr;

// Called by winmm as TimeProc(id, msg, user, dw1, dw2); `user` is the slot index.
void __stdcall mw2_timer_thunk(u32, u32, u32, u32, u32);

using WaveProc = void(__stdcall*)(void*, u32, u32, u32, u32);
using WaveOutOpen = u32(__stdcall*)(void**, u32, const void*, u32, u32, u32);
WaveOutOpen mw2_real_wave_out_open = nullptr;
// Calls proc(hwo, msg, instance, p1, p2), restoring ESP and EBX/ESI/EDI/EBP itself.
void __stdcall mw2_call_wave(WaveProc proc, void* hwo, u32 msg, u32 instance, u32 p1, u32 p2);
}

asm(R"(
    .text
    .globl _mw2_call_wave@24
_mw2_call_wave@24:
    pushl %ebp
    movl %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    pushl 28(%ebp)
    pushl 24(%ebp)
    pushl 20(%ebp)
    pushl 16(%ebp)
    pushl 12(%ebp)
    calll *8(%ebp)
    leal -12(%ebp), %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    retl $24
)");

asm(R"(
    .text
    .globl _mw2_timer_thunk@20
_mw2_timer_thunk@20:
    pushl %ebp
    movl %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 16(%ebp), %eax            # slot index
    andl $15, %eax
    leal _mw2_timer_slots(,%eax,8), %eax
    pushl 24(%ebp)
    pushl 20(%ebp)
    pushl 4(%eax)                  # original dwUser
    pushl 12(%ebp)
    pushl 8(%ebp)
    calll *(%eax)
    leal -12(%ebp), %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    retl $20
)");

namespace {
u32 g_next_slot = 0;

u32 __stdcall time_set_event_hook(u32 delay, u32 resolution, TimeProc callback, u32 user, u32 flags) {
    // flags & 0x30 selects event/pulse modes in which `callback` is a handle.
    if (!callback || (flags & 0x30) != 0 || g_next_slot >= 16)
        return mw2_real_time_set_event(delay, resolution, callback, user, flags);
    const u32 slot = g_next_slot++;
    mw2_timer_slots[slot] = {callback, user};
    return mw2_real_time_set_event(delay, resolution, &mw2_timer_thunk, slot, flags);
}

// waveOut callback messages, queued for the delivery thread.
struct WaveMessage { void* hwo; u32 msg, slot, p1, p2; };
struct WaveSlot { WaveProc proc; u32 instance; };
WaveSlot g_wave_slots[8];
u32 g_wave_count = 0;
WaveMessage g_wave_queue[256];
u32 g_wave_head = 0, g_wave_tail = 0;
alignas(4) u8 g_wave_lock[64];    // CRITICAL_SECTION (24 bytes on x86)
void* g_wave_ready = nullptr;      // Counting semaphore of queued messages.

u32 __stdcall wave_delivery(void*) {
    for (;;) {
        WaitForSingleObject(g_wave_ready, 0xffffffffu);
        EnterCriticalSection(g_wave_lock);
        const WaveMessage m = g_wave_queue[g_wave_tail];
        g_wave_tail = (g_wave_tail + 1) & 255;
        LeaveCriticalSection(g_wave_lock);
        const WaveSlot& s = g_wave_slots[m.slot];
        mw2_call_wave(s.proc, m.hwo, m.msg, s.instance, m.p1, m.p2);
    }
}

void __stdcall wave_thunk(void* hwo, u32 msg, u32 slot, u32 p1, u32 p2) {
    EnterCriticalSection(g_wave_lock);
    if (((g_wave_head + 1) & 255) != g_wave_tail) {
        g_wave_queue[g_wave_head] = {hwo, msg, slot, p1, p2};
        g_wave_head = (g_wave_head + 1) & 255;
        LeaveCriticalSection(g_wave_lock);
        ReleaseSemaphore(g_wave_ready, 1, nullptr);
        return;
    }
    LeaveCriticalSection(g_wave_lock); // Full: drop rather than block the caller.
}

u32 __stdcall wave_out_open_hook(void** hwo, u32 device, const void* format, u32 callback, u32 instance, u32 flags) {
    // CALLBACK_FUNCTION (0x30000) only, and not WAVE_FORMAT_QUERY (1).
    if ((flags & 0x70000u) != 0x30000u || (flags & 1u) || !callback || g_wave_count >= 8)
        return mw2_real_wave_out_open(hwo, device, format, callback, instance, flags);
    if (!g_wave_ready) {
        InitializeCriticalSection(g_wave_lock);
        g_wave_ready = CreateSemaphoreA(nullptr, 0, 256, nullptr);
        u32 id = 0;
        if (!g_wave_ready || !CreateThread(nullptr, 0, &wave_delivery, nullptr, 0, &id))
            return mw2_real_wave_out_open(hwo, device, format, callback, instance, flags);
    }
    const u32 slot = g_wave_count++;
    g_wave_slots[slot] = {reinterpret_cast<WaveProc>(callback), instance};
    return mw2_real_wave_out_open(hwo, device, format, reinterpret_cast<u32>(&wave_thunk), slot, flags);
}

// ---- 5:5:5 view of Wine's 5:6:5 DirectDraw surfaces -------------------------
using DirectDrawCreateFn = i32(__stdcall*)(void*, void**, void*);
using CreateSurfaceFn = i32(__stdcall*)(void*, void*, void**, void*);
using LockFn = i32(__stdcall*)(void*, const i32*, u8*, u32, void*);
using UnlockFn = i32(__stdcall*)(void*, void*);
DirectDrawCreateFn g_real_ddraw_create = nullptr;
CreateSurfaceFn g_real_create_surface = nullptr;
LockFn g_real_lock = nullptr;
UnlockFn g_real_unlock = nullptr;
struct Locked { void* surface; u8* bits; i32 pitch; i32 width, height; };
Locked g_locked[16];
// Memory of every 5:6:5 surface the hook has converted. Textures MW2 builds inside
// DirectDraw surfaces therefore hold 5:6:5 texels once unlocked (mw2_in_565_surface).
struct Range { const u8* begin; const u8* end; };
Range g_ranges[1024];
u32 g_range_count = 0;
void remember(const u8* bits, i32 pitch, i32 height) {
    if (pitch <= 0 || height <= 0) return;
    const u8* end = bits + pitch * height;
    for (u32 i = 0; i < g_range_count; ++i)
        if (g_ranges[i].begin == bits) { g_ranges[i].end = end; return; }
    if (g_range_count < 1024) g_ranges[g_range_count++] = {bits, end};
}

bool patch_slot(void** slot, void* replacement, void** original) {
    u32 old = 0;
    if (!VirtualProtect(slot, 4, 0x04, &old)) return false;
    *original = *slot;
    *slot = replacement;
    VirtualProtect(slot, 4, old, &old);
    return true;
}

void convert(u8* bits, i32 pitch, i32 width, i32 height, bool to555) {
    for (i32 y = 0; y < height; ++y) {
        u16* row = reinterpret_cast<u16*>(bits + y * pitch);
        for (i32 x = 0; x < width; ++x) {
            const u32 p = row[x];
            // The low green bit of 5:6:5 carries the 1:5:5:5 alpha bit, so the round trip
            // is lossless and the shim can still read the texel alpha (state 10 = 3).
            if (to555) {
                row[x] = static_cast<u16>(((p & 0x20) << 10) | ((p >> 11) << 10) | (((p >> 6) & 31) << 5) | (p & 31));
            } else {
                const u32 g = (p >> 5) & 31;
                row[x] = static_cast<u16>((((p >> 10) & 31) << 11) | (((g << 1) | (p >> 15)) << 5) | (p & 31));
            }
        }
    }
}

i32 __stdcall lock_hook(void* surface, const i32* rect, u8* desc, u32 flags, void* event) {
    const i32 hr = g_real_lock(surface, rect, desc, flags, event);
    if (hr != 0 || !desc) return hr;
    // DDSURFACEDESC: dwHeight +8, dwWidth +0xc, lPitch +0x10, lpSurface +0x24,
    // ddpfPixelFormat +0x48 (flags +0x4c, bit count +0x54, green mask +0x5c).
    const u32 pf_flags = *reinterpret_cast<u32*>(desc + 0x4c);
    if (!(pf_flags & 0x40u) || *reinterpret_cast<u32*>(desc + 0x54) != 16 ||
        *reinterpret_cast<u32*>(desc + 0x5c) != 0x7e0u)
        return hr;
    Locked l{surface, *reinterpret_cast<u8**>(desc + 0x24), *reinterpret_cast<i32*>(desc + 0x10),
             rect ? rect[2] - rect[0] : *reinterpret_cast<i32*>(desc + 0xc),
             rect ? rect[3] - rect[1] : *reinterpret_cast<i32*>(desc + 8)};
    for (const Locked& slot : g_locked)
        if (slot.surface == surface) return hr;  // Already converted by an outer lock.
    for (Locked& slot : g_locked) {
        if (slot.surface) continue;
        slot = l;
        convert(l.bits, l.pitch, l.width, l.height, true);
        remember(l.bits, l.pitch, l.height);
        break;
    }
    return hr;
}

i32 __stdcall unlock_hook(void* surface, void* data) {
    for (Locked& slot : g_locked) {
        if (slot.surface != surface) continue;
        convert(slot.bits, slot.pitch, slot.width, slot.height, false);
        slot.surface = nullptr;
        break;
    }
    return g_real_unlock(surface, data);
}

i32 __stdcall create_surface_hook(void* ddraw, void* desc, void** surface, void* outer) {
    const i32 hr = g_real_create_surface(ddraw, desc, surface, outer);
    if (hr == 0 && surface && *surface && !g_real_lock) {
        void** vtable = *static_cast<void***>(*surface);
        void* original = nullptr;
        if (patch_slot(&vtable[0x64 / 4], reinterpret_cast<void*>(&lock_hook), &original))
            g_real_lock = reinterpret_cast<LockFn>(original);
        if (patch_slot(&vtable[0x80 / 4], reinterpret_cast<void*>(&unlock_hook), &original))
            g_real_unlock = reinterpret_cast<UnlockFn>(original);
    }
    return hr;
}

i32 __stdcall ddraw_create_hook(void* guid, void** ddraw, void* outer) {
    const i32 hr = g_real_ddraw_create(guid, ddraw, outer);
    if (hr == 0 && ddraw && *ddraw && !g_real_create_surface) {
        void** vtable = *static_cast<void***>(*ddraw);
        void* original = nullptr;
        if (patch_slot(&vtable[0x18 / 4], reinterpret_cast<void*>(&create_surface_hook), &original))
            g_real_create_surface = reinterpret_cast<CreateSurfaceFn>(original);
    }
    return hr;
}

u32 word(const u8* p) { return *reinterpret_cast<const u32*>(p); }
bool same(const char* a, const char* b) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    while (*a && *b) if (lower(*a++) != lower(*b++)) return false;
    return *a == *b;
}

bool patch_import(void* module, const char* dll, const char* function, void* replacement, void** original) {
    auto base = static_cast<u8*>(module);
    if (!base || base[0] != 'M' || base[1] != 'Z') return false;
    const u8* nt = base + word(base + 0x3c);
    const u32 import_rva = word(nt + 0x80);
    if (!import_rva) return false;
    for (const u8* desc = base + import_rva; word(desc + 12); desc += 20) {
        if (!same(reinterpret_cast<const char*>(base + word(desc + 12)), dll)) continue;
        const u32 names = word(desc) ? word(desc) : word(desc + 16);
        u32* iat = reinterpret_cast<u32*>(base + word(desc + 16));
        const u32* lookup = reinterpret_cast<const u32*>(base + names);
        for (u32 i = 0; lookup[i]; ++i) {
            if (lookup[i] & 0x80000000u) continue;
            if (!same(reinterpret_cast<const char*>(base + lookup[i] + 2), function)) continue;
            u32 old = 0;
            if (!VirtualProtect(&iat[i], 4, 0x04 /*PAGE_READWRITE*/, &old)) return false;
            *original = reinterpret_cast<void*>(iat[i]);
            iat[i] = reinterpret_cast<u32>(replacement);
            VirtualProtect(&iat[i], 4, old, &old);
            return true;
        }
    }
    return false;
}
}  // namespace

extern "C" int mw2_in_565_surface(const void* p) {
    const u8* q = static_cast<const u8*>(p);
    for (u32 i = 0; i < g_range_count; ++i)
        if (q >= g_ranges[i].begin && q < g_ranges[i].end) return 1;
    return 0;
}

// Import-table redirection for the diagnostics in ati3dcif.cpp (the MW2_CIF_SOUND log).
extern "C" int mw2_patch_module_import(const char* module, const char* dll, const char* function, void* replacement,
                                       void** original) {
    return patch_import(GetModuleHandleA(module), dll, function, replacement, original) ? 1 : 0;
}

extern "C" int mw2_apply_compat() {
    char flag[8];
    if (GetEnvironmentVariableA("MW2_CIF_NO_COMPAT", flag, sizeof flag) - 1 < sizeof flag - 1 && flag[0] == '1')
        return 0;
    char no555[8];
    void* mw2 = GetModuleHandleA("MW2.DLL");
    if (mw2 && !g_real_ddraw_create &&
        !(GetEnvironmentVariableA("MW2_CIF_NO_555", no555, sizeof no555) - 1 < sizeof no555 - 1 && no555[0] == '1')) {
        void* original = nullptr;
        if (patch_import(mw2, "DDRAW.dll", "DirectDrawCreate", reinterpret_cast<void*>(&ddraw_create_hook), &original))
            g_real_ddraw_create = reinterpret_cast<DirectDrawCreateFn>(original);
    }
    void* wail = GetModuleHandleA("WAIL32.DLL");
    if (!wail || mw2_real_time_set_event) return 0;
    void* original = nullptr;
    if (!patch_import(wail, "WINMM.dll", "timeSetEvent", reinterpret_cast<void*>(&time_set_event_hook), &original))
        return 0;
    mw2_real_time_set_event = reinterpret_cast<TimeSetEvent>(original);
    if (patch_import(wail, "WINMM.dll", "waveOutOpen", reinterpret_cast<void*>(&wave_out_open_hook), &original))
        mw2_real_wave_out_open = reinterpret_cast<WaveOutOpen>(original);
    return 1;
}
