// Optional Linux/i386 oracle for reviewed functions in a caller-owned DLL.
// Build without libc; see compare_native_physics.py. No DLL entry point/imports
// are invoked, and no original machine code or game assets are embedded here.
using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned int;
using i32 = int;
static_assert(sizeof(u32) == 4 && sizeof(void*) == 4);

struct Request {
    u32 operation; // 0 length; 1 sphere; 2 Euler; 3 perspective; 4 ray/point; 5 heading.
    float candidate[3], velocity[3], center[3];
    float mover_radius, obstacle_radius;
    u32 flags; // BWD low16; 0x100 disables the object. 0x50 class forbidden.
};
struct Response {
    u32 hit;
    float position[3], velocity[3], normal[3], length;
};
static_assert(sizeof(Request) == 52 && sizeof(Response) == 44);

static i32 syscall3(u32 number, u32 a, u32 b, u32 c) {
    i32 result;
    asm volatile("int $0x80" : "=a"(result) : "0"(number), "b"(a), "c"(b), "d"(c) : "memory", "cc");
    return result;
}
[[noreturn]] static void finish(u32 status) {
    syscall3(1, status, 0, 0);
    __builtin_unreachable();
}
template<unsigned N> [[noreturn]] static void fail(const char (&message)[N], u32 status) {
    syscall3(4, 2, reinterpret_cast<u32>(message), N - 1);
    finish(status);
}
static u32 word(const u8* p) {
    return static_cast<u32>(p[0]) | (static_cast<u32>(p[1]) << 8) |
        (static_cast<u32>(p[2]) << 16) | (static_cast<u32>(p[3]) << 24);
}
static u16 half(const u8* p) { return static_cast<u16>(p[0] | (static_cast<u16>(p[1]) << 8)); }
static void copy(u8* destination, const u8* source, u32 size) {
    for (u32 i = 0; i < size; ++i) destination[i] = source[i];
}
static void clear(u8* destination, u32 size) {
    for (u32 i = 0; i < size; ++i) destination[i] = 0;
}
static void store_u32(u8* memory, u32 offset, u32 value) { *reinterpret_cast<u32*>(memory + offset) = value; }
static void store_float(u8* memory, u32 offset, float value) { *reinterpret_cast<float*>(memory + offset) = value; }
static float load_float(const u8* memory, u32 offset) { return *reinterpret_cast<const float*>(memory + offset); }

alignas(4096) static u8 file_bytes[1024 * 1024];
alignas(4) static u8 head[0x20], obstacle[0x80], mover[0x120];

static void map_image(const char* path) {
    const i32 descriptor = syscall3(5, reinterpret_cast<u32>(path), 0, 0);
    if (descriptor < 0) fail("Cannot open reviewed DLL\n", 2);
    u32 size = 0;
    while (size < sizeof(file_bytes)) {
        const auto received = syscall3(3, static_cast<u32>(descriptor),
            reinterpret_cast<u32>(file_bytes + size), sizeof(file_bytes) - size);
        if (received == -4) continue;
        if (received < 0) fail("Cannot read reviewed DLL\n", 2);
        if (received == 0) break;
        size += static_cast<u32>(received);
    }
    syscall3(6, static_cast<u32>(descriptor), 0, 0);
    if (size < 64 || size == sizeof(file_bytes) || half(file_bytes) != 0x5a4d)
        fail("Invalid reviewed DLL file\n", 2);
    const auto pe = word(file_bytes + 60);
    if (pe > size - 24 || word(file_bytes + pe) != 0x4550 || half(file_bytes + pe + 4) != 0x14c)
        fail("Expected i386 PE DLL\n", 2);
    const auto optional = pe + 24;
    const auto optional_size = half(file_bytes + pe + 20);
    const auto sections = half(file_bytes + pe + 6);
    if (optional_size < 64 || optional + optional_size > size || half(file_bytes + optional) != 0x10b)
        fail("Expected PE32 optional header\n", 2);
    const auto base = word(file_bytes + optional + 28);
    const auto image_size = word(file_bytes + optional + 56);
    const auto table = optional + optional_size;
    if (base != 0x10000000 || image_size != 0x1ac000 || sections != 8 ||
        table > size || sections * 40 > size - table)
        fail("DLL image differs from reviewed layout\n", 2);
    // MAP_FIXED_NOREPLACE: never overwrite the harness or an existing mapping.
    u32 mapping[6]{base, image_size, 3, 0x100022, 0xffffffffu, 0};
    const auto mapped = syscall3(90, reinterpret_cast<u32>(mapping), 0, 0);
    if (static_cast<u32>(mapped) != base) fail("Cannot map original image at reviewed base\n", 2);
    auto* image = reinterpret_cast<u8*>(base);
    for (u32 i = 0; i < sections; ++i) {
        const auto* entry = file_bytes + table + i * 40;
        const auto rva = word(entry + 12), raw_size = word(entry + 16), raw = word(entry + 20);
        if (rva > image_size || raw_size > image_size - rva || raw > size || raw_size > size - raw)
            fail("Invalid PE section range\n", 2);
        copy(image + rva, file_bytes + raw, raw_size);
    }
    // Only the original text pages are executable; original writable state stays RW.
    if (syscall3(125, base + 0x1000, 0x6f000, 5) != 0)
        fail("Cannot enable reviewed text pages\n", 2);
    *reinterpret_cast<u32*>(0x10199d98) = 0; // Use ordinary x87 divide, not legacy Pentium workaround.
}

static bool receive(Request& request) {
    auto* destination = reinterpret_cast<u8*>(&request);
    u32 size = 0;
    while (size < sizeof(request)) {
        const auto received = syscall3(3, 0, reinterpret_cast<u32>(destination + size), sizeof(request) - size);
        if (received == -4) continue;
        if (received < 0) fail("Cannot read probe request\n", 3);
        if (received == 0) {
            if (size != 0) fail("Truncated probe request\n", 3);
            return false;
        }
        size += static_cast<u32>(received);
    }
    return true;
}
static void send(const Response& response) {
    const auto* source = reinterpret_cast<const u8*>(&response);
    u32 size = 0;
    while (size < sizeof(response)) {
        const auto sent = syscall3(4, 1, reinterpret_cast<u32>(source + size), sizeof(response) - size);
        if (sent == -4) continue;
        if (sent <= 0) fail("Cannot write probe response\n", 3);
        size += static_cast<u32>(sent);
    }
}
extern "C" [[noreturn]] void probe_main(u32* initial_stack) {
    if (initial_stack[0] != 2) fail("Usage: native_physics_probe /absolute/path/MW2.DLL\n", 2);
    map_image(reinterpret_cast<const char*>(initial_stack[2]));
    asm volatile("fninit");
    // The retained assembly ends RET0xc: this function pops its three arguments.
    // Treating Ghidra's unlabeled signature as cdecl corrupts the caller stack.
    using Length = float (__attribute__((stdcall)) *)(float, float, float);
    using Sphere = u32 (__attribute__((fastcall)) *)(void*, float*, float*, float*, u32*);
    const auto native_length = reinterpret_cast<Length>(0x1002f390);
    const auto native_sphere = reinterpret_cast<Sphere>(0x1000c5d0);
    // ECX=matrix, EDX=mode, six float stack arguments; RET 0x18.
    using Matrix = void (__attribute__((fastcall)) *)(float*, u32, float, float, float, float, float, float);
    const auto native_matrix = reinterpret_cast<Matrix>(0x1002e150);
    using Projection = void (__attribute__((fastcall)) *)(void*);
    const auto native_projection = reinterpret_cast<Projection>(0x1002e820);
    using WorldRay = u32 (__attribute__((fastcall)) *)(float*, u32*, i32);
    const auto native_world_ray = reinterpret_cast<WorldRay>(0x10010940);
    using InitializeAngles = u32 (*)();
    reinterpret_cast<InitializeAngles>(0x1002f010)();
    using Heading = float (__attribute__((stdcall)) *)(float,float);
    const auto native_heading = reinterpret_cast<Heading>(0x1002f180);
    Request request;
    while (receive(request)) {
        if (request.operation > 5 || request.flags > 0xffff || (request.flags & 0xf0) == 0x50)
            fail("Probe operation or flags outside reviewed branches\n", 3);
        Response response{};
        if (request.operation == 5) {
            response.length=native_heading(request.candidate[0],request.candidate[2]);
            send(response);
            continue;
        }
        if (request.operation == 4) {
            // Only reviewed kind-6 bound-sphere dispatch; no imports or mover
            // callbacks. `mover_radius` carries the self selector for this op.
            if (request.mover_radius < -1 || request.mover_radius > 65535 ||
                request.obstacle_radius <= 0 || request.obstacle_radius > 1000000)
                fail("Ray request outside reviewed input bounds\n", 3);
            clear(head, sizeof(head)); clear(obstacle, sizeof(obstacle));
            store_u32(head, 0x10, request.flags & 0x800u ? 0 : reinterpret_cast<u32>(obstacle));
            store_u32(obstacle, 0, request.flags << 16);
            store_u32(obstacle, 0x14, 3); // owning mover ID
            store_u32(obstacle, 0x24, 6);
            store_float(obstacle, 0x40, request.obstacle_radius);
            float ray[14]{};
            for (int i=0;i<3;++i) {
                ray[i]=request.candidate[i]; ray[i+3]=request.velocity[i];
                ray[i+6]=request.velocity[i]-request.candidate[i];
                store_float(obstacle, 0x34+static_cast<u32>(i)*4, request.center[i]);
                *reinterpret_cast<float*>(0x1017f7a0+static_cast<u32>(i)*4)=0;
            }
            *reinterpret_cast<u32*>(0x1017f6a0)=reinterpret_cast<u32>(head);
            // Let FUN_1000b700 compute the original cached length and direction.
            u32 hit_object=0;
            response.hit=native_world_ray(ray,&hit_object,static_cast<i32>(request.mover_radius));
            for (int i=0;i<3;++i) {
                response.position[i]=ray[i+3];
                if (response.hit) response.normal[i]=*reinterpret_cast<float*>(0x1017f7a0+static_cast<u32>(i)*4);
            }
            if (response.hit) response.length=ray[12];
            send(response);
            continue;
        }
        if (request.operation == 3) {
            if (request.candidate[0] < 2 || request.candidate[0] > 4096 ||
                request.candidate[1] < 2 || request.candidate[1] > 4096 ||
                request.candidate[2] < 0 || request.candidate[2] > 32 ||
                request.velocity[0] < 0.1f || request.velocity[0] > 4)
                fail("Perspective request outside reviewed input bounds\n", 3);
            alignas(4) u8 camera[0xac]{};
            store_float(camera, 0x18, request.candidate[2]);
            store_float(camera, 0x44, request.velocity[0]);
            store_u32(camera, 0x30, static_cast<u32>(request.candidate[0]) - 1);
            store_u32(camera, 0x38, static_cast<u32>(request.candidate[1]) - 1);
            *reinterpret_cast<u32*>(0x101829b4) = 1;
            native_projection(camera);
            response.position[0] = load_float(camera, 0x8c);
            response.position[1] = load_float(camera, 0x90);
            response.position[2] = load_float(camera, 0x3c);
            response.velocity[0] = static_cast<float>(word(camera + 0x7c));
            response.velocity[1] = static_cast<float>(word(camera + 0x80));
            response.velocity[2] = static_cast<float>(word(camera + 0x84));
            response.normal[0] = static_cast<float>(word(camera + 0x88));
            response.normal[1] = load_float(camera, 0x9c);
            response.normal[2] = load_float(camera, 0xa0);
            send(response);
            continue;
        }
        if (request.operation == 2) {
            float matrix[12]{};
            native_matrix(matrix, 0, request.candidate[0], request.candidate[1], request.candidate[2], 0, 0, 0);
            for (int i = 0; i < 3; ++i) {
                response.position[i] = matrix[i];
                response.velocity[i] = matrix[i + 3];
                response.normal[i] = matrix[i + 6];
            }
            send(response);
            continue;
        }
        for (int i = 0; i < 3; ++i) {
            response.position[i] = request.candidate[i];
            response.velocity[i] = request.velocity[i];
        }
        response.length = native_length(request.candidate[0], request.candidate[1], request.candidate[2]);
        if (request.operation == 1) {
            clear(head, sizeof(head)); clear(obstacle, sizeof(obstacle)); clear(mover, sizeof(mover));
            store_u32(head, 0x10, reinterpret_cast<u32>(obstacle));
            store_u32(obstacle, 0, request.flags << 16);
            store_u32(obstacle, 0x24, 6);
            store_float(obstacle, 0x40, request.obstacle_radius);
            store_float(mover, 0xe8, request.mover_radius);
            for (int i = 0; i < 3; ++i) {
                store_float(obstacle, 0x34 + static_cast<u32>(i) * 4, request.center[i]);
                store_float(mover, 0xf4 + static_cast<u32>(i) * 4, request.velocity[i]);
                store_float(mover, 0x100 + static_cast<u32>(i) * 4, request.velocity[i]);
                *reinterpret_cast<float*>(0x1017f7a0 + static_cast<u32>(i) * 4) = 0;
            }
            *reinterpret_cast<u32*>(0x1017f6a0) = reinterpret_cast<u32>(head);
            u32 hit_object = 0;
            response.hit = native_sphere(mover, &response.position[0], &response.position[1],
                &response.position[2], &hit_object);
            for (int i = 0; i < 3; ++i) {
                response.velocity[i] = load_float(mover, 0xf4 + static_cast<u32>(i) * 4);
                response.normal[i] = *reinterpret_cast<const float*>(0x1017f7a0 + static_cast<u32>(i) * 4);
            }
        }
        send(response);
    }
    finish(0);
}

asm(".global _start\n"
    "_start:\n"
    "xor %ebp,%ebp\n"
    "mov %esp,%eax\n"
    "and $-16,%esp\n"
    "sub $12,%esp\n"
    "push %eax\n"
    "call probe_main\n");
