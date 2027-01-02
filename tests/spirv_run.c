/* Run compute shaders on a Vulkan device and compare every byte they leave in
 * memory with a native function built from the same graph.
 * Usage: spirv_run DIRECTORY FIRST STEP [DEVICE] < names
 * With part of a device name, or "" for the first GPU, it uses that device
 * in place of the software driver. Then it skips the shaders that the device
 * lacks a feature for, and reports differences without stopping. */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <vulkan/vulkan.h>
#include <xmmintrin.h>

enum { ROWS = 64, WORDS = 64, GUARD = 64, COUNT = 50, MEMBERS = 32 };
#define BYTES ((ROWS * WORDS + 2 * GUARD) * sizeof(uint64_t))

typedef void (*Kernel)(uint32_t id, uint64_t *data, uint32_t count, uint64_t seed);
typedef void (*Pair)(uint32_t id, uint64_t *left, uint64_t *right);
typedef void (*Grid)(uint32_t x, uint32_t y, uint32_t z, uint32_t *data);

typedef void (*Member)(uint32_t local, uint32_t group, uint64_t *data, uint64_t *shared, uint32_t *words);

/* The pushed parameters, in the layout a C compiler gives them. */
struct Push {
    uint64_t data;
    uint32_t count;
    uint64_t seed;
};

/* The same without the address, for kernels that use a storage buffer. */
struct BufferPush {
    uint32_t count;
    uint64_t seed;
};

static VkInstance instance;
static VkPhysicalDevice physical;
static VkDevice device;
static VkQueue queue;
static VkCommandPool pool;
static VkCommandBuffer commands;
static VkPipelineLayout layout;
static VkDescriptorSetLayout set_layout;
static VkDescriptorSet set;
static uint64_t *mapped, address;
/* Part of a device name, or null for the software driver. */
static const char *wanted;
static const char *current = "the device";
static VkPhysicalDeviceFeatures2 have = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
static VkPhysicalDevice16BitStorageFeatures have16 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES};
static VkPhysicalDeviceVulkan12Features have12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
static VkPhysicalDeviceVulkan12Properties props12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
static uint64_t initial[BYTES / 8], expected[BYTES / 8], flushed[BYTES / 8];

static void check(VkResult r, const char *what) {
    if (r != VK_SUCCESS) {
        fprintf(stderr, "%s: %s failed with %d\n", current, what, r);
        exit(1);
    }
}

/* The validation layer knows which feature each module has to enable. */
static VkBool32 complain(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT type,
                         const VkDebugUtilsMessengerCallbackDataEXT *data, void *unused) {
    (void)severity, (void)type, (void)unused;
    fprintf(stderr, "%s: %s\n", current, data->pMessage);
    exit(1);
}

static void open_instance(void) {
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_2};
    VkInstanceCreateInfo info = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
    const char *layer = "VK_LAYER_KHRONOS_validation", *extension = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    if (!wanted) {
        info.enabledLayerCount = info.enabledExtensionCount = 1;
        info.ppEnabledLayerNames = &layer;
        info.ppEnabledExtensionNames = &extension;
    }
    VkResult r = vkCreateInstance(&info, NULL, &instance);
    if (r == VK_ERROR_LAYER_NOT_PRESENT) fprintf(stderr, "install vulkan-validationlayers\n");
    check(r, "vkCreateInstance");
    if (wanted) return;
    VkDebugUtilsMessengerCreateInfoEXT m = {
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT, .pfnUserCallback = complain};
    VkDebugUtilsMessengerEXT messenger;
    PFN_vkCreateDebugUtilsMessengerEXT create =
        (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT");
    check(create(instance, &m, NULL, &messenger), "vkCreateDebugUtilsMessengerEXT");
}

static void open_device(void) {
    /* Software unless asked, so that every host runs the same driver. */
    VkPhysicalDevice list[16];
    uint32_t n = 16;
    VkResult r = vkEnumeratePhysicalDevices(instance, &n, list);
    if (r != VK_INCOMPLETE) check(r, "vkEnumeratePhysicalDevices");
    VkPhysicalDeviceProperties props;
    for (uint32_t i = 0; i < n && !physical; i++) {
        vkGetPhysicalDeviceProperties(list[i], &props);
        int software = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
        int fits = wanted ? strstr(props.deviceName, wanted) && (*wanted || !software) : software;
        if (fits && props.apiVersion >= VK_API_VERSION_1_2)
            physical = list[i];
    }
    if (!physical) {
        fprintf(stderr, wanted ? "no such Vulkan 1.2 device\n"
                               : "no software Vulkan 1.2 driver, install mesa-vulkan-drivers\n");
        exit(1);
    }
    have.pNext = &have12;
    have12.pNext = &have16;
    vkGetPhysicalDeviceFeatures2(physical, &have);
    VkPhysicalDeviceProperties2 all = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &props12};
    vkGetPhysicalDeviceProperties2(physical, &all);
    if (wanted) printf("%s, %s %s\n", props.deviceName, props12.driverName, props12.driverInfo);
    if (!have.features.shaderInt64 || !have12.bufferDeviceAddress) {
        fprintf(stderr, "%s lacks a feature that every shader uses\n", props.deviceName);
        exit(1);
    }
    float priority = 1;
    VkDeviceQueueCreateInfo q = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                 .queueCount = 1, .pQueuePriorities = &priority};
    VkQueueFamilyProperties families[8];
    n = 8;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, families);
    while (q.queueFamilyIndex < n && !(families[q.queueFamilyIndex].queueFlags & VK_QUEUE_COMPUTE_BIT))
        q.queueFamilyIndex++;
    /* Only what the shaders use. */
    VkPhysicalDevice16BitStorageFeatures want16 = {.sType = have16.sType,
                                                   .storageBuffer16BitAccess = have16.storageBuffer16BitAccess};
    VkPhysicalDeviceVulkan12Features want12 = {.sType = have12.sType, .pNext = &want16, .bufferDeviceAddress = VK_TRUE,
                                               .storageBuffer8BitAccess = have12.storageBuffer8BitAccess,
                                               .shaderInt8 = have12.shaderInt8,
                                               .shaderBufferInt64Atomics = have12.shaderBufferInt64Atomics,
                                               .shaderSharedInt64Atomics = have12.shaderSharedInt64Atomics};
    VkPhysicalDeviceFeatures want = {.shaderInt64 = VK_TRUE, .shaderFloat64 = have.features.shaderFloat64,
                                     .shaderInt16 = have.features.shaderInt16};
    VkDeviceCreateInfo d = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &want12,
                            .queueCreateInfoCount = 1, .pQueueCreateInfos = &q, .pEnabledFeatures = &want};
    check(vkCreateDevice(physical, &d, NULL, &device), "vkCreateDevice");
    vkGetDeviceQueue(device, q.queueFamilyIndex, 0, &queue);
    VkCommandPoolCreateInfo p = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                 .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                 .queueFamilyIndex = q.queueFamilyIndex};
    check(vkCreateCommandPool(device, &p, NULL, &pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo c = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                     .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                     .commandBufferCount = 1};
    check(vkAllocateCommandBuffers(device, &c, &commands), "vkAllocateCommandBuffers");
    VkDescriptorSetLayoutBinding slots[2];
    for (uint32_t i = 0; i < 2; i++)
        slots[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                                  .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
    VkDescriptorSetLayoutCreateInfo s = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                         .bindingCount = 2, .pBindings = slots};
    check(vkCreateDescriptorSetLayout(device, &s, NULL, &set_layout), "vkCreateDescriptorSetLayout");
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(struct Push)};
    VkPipelineLayoutCreateInfo l = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                    .setLayoutCount = 1, .pSetLayouts = &set_layout,
                                    .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
    check(vkCreatePipelineLayout(device, &l, NULL, &layout), "vkCreatePipelineLayout");
}

static void open_buffer(void) {
    VkBufferCreateInfo b = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = BYTES,
                            .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    VkBuffer buffer;
    check(vkCreateBuffer(device, &b, NULL, &buffer), "vkCreateBuffer");
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(device, buffer, &need);
    VkPhysicalDeviceMemoryProperties kinds;
    vkGetPhysicalDeviceMemoryProperties(physical, &kinds);
    VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t kind = 0;
    while (kind < kinds.memoryTypeCount &&
           (!(need.memoryTypeBits >> kind & 1) || (kinds.memoryTypes[kind].propertyFlags & flags) != flags))
        kind++;
    VkMemoryAllocateFlagsInfo f = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                                   .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo a = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &f,
                              .allocationSize = need.size, .memoryTypeIndex = kind};
    VkDeviceMemory memory;
    check(vkAllocateMemory(device, &a, NULL, &memory), "vkAllocateMemory");
    check(vkBindBufferMemory(device, buffer, memory, 0), "vkBindBufferMemory");
    check(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, (void **)&mapped), "vkMapMemory");
    VkBufferDeviceAddressInfo i = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buffer};
    address = vkGetBufferDeviceAddress(device, &i);
    /* Binding 0 is the whole table, and binding 1 its second half. */
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
    VkDescriptorPoolCreateInfo p = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1,
                                    .poolSizeCount = 1, .pPoolSizes = &size};
    VkDescriptorPool sets;
    check(vkCreateDescriptorPool(device, &p, NULL, &sets), "vkCreateDescriptorPool");
    VkDescriptorSetAllocateInfo d = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = sets,
                                     .descriptorSetCount = 1, .pSetLayouts = &set_layout};
    check(vkAllocateDescriptorSets(device, &d, &set), "vkAllocateDescriptorSets");
    for (uint32_t n = 0; n < 2; n++) {
        VkDescriptorBufferInfo part = {buffer, (GUARD + n * ROWS / 2 * WORDS) * 8, (ROWS - n * ROWS / 2) * WORDS * 8};
        VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = n,
                                  .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                  .pBufferInfo = &part};
        vkUpdateDescriptorSets(device, 1, &w, 0, NULL);
    }
}

/* Whether the device has what the module declares. */
static int supported(const uint32_t *words, size_t n) {
    int shared = 0, atomics = 0;
    for (size_t i = 5; i < n && words[i] >> 16; i += words[i] >> 16) {
        uint32_t op = words[i] & 0xffff, *p = (uint32_t *)words + i + 1;
        VkBool32 ok = VK_TRUE;
        if (op == 17) /* OpCapability */
            switch (p[0]) {
            case 10: ok = have.features.shaderFloat64; break;
            case 12: atomics = 1; break;
            case 22: ok = have.features.shaderInt16; break;
            case 39: ok = have12.shaderInt8; break;
            case 4433: ok = have16.storageBuffer16BitAccess; break;
            case 4448: ok = have12.storageBuffer8BitAccess; break;
            }
        if (op == 16 && p[1] == 4461) /* OpExecutionMode SignedZeroInfNanPreserve */
            ok = p[2] == 64 ? props12.shaderSignedZeroInfNanPreserveFloat64 : props12.shaderSignedZeroInfNanPreserveFloat32;
        if (op == 16 && p[1] == 4462) /* RoundingModeRTE */
            ok = p[2] == 64 ? props12.shaderRoundingModeRTEFloat64 : props12.shaderRoundingModeRTEFloat32;
        if (op == 59 && p[2] == 4) shared = 1; /* OpVariable in workgroup memory */
        if (!ok) return 0;
    }
    return !atomics || (have12.shaderBufferInt64Atomics && (!shared || have12.shaderSharedInt64Atomics));
}

/* Null if the device lacks a feature. */
static VkPipeline open_pipeline(const char *path) {
    static uint32_t words[1 << 20];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(words, 4, sizeof words / 4, f) : 0;
    if (!n || !feof(f)) {
        fprintf(stderr, "cannot read %s\n", path);
        exit(1);
    }
    fclose(f);
    if (!supported(words, n)) {
        if (wanted) return VK_NULL_HANDLE;
        fprintf(stderr, "the software driver lacks a feature of %s\n", current);
        exit(1);
    }
    VkShaderModuleCreateInfo m = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                  .codeSize = n * 4, .pCode = words};
    VkShaderModule module;
    check(vkCreateShaderModule(device, &m, NULL, &module), "vkCreateShaderModule");
    VkComputePipelineCreateInfo p = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                     .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                               .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"},
                                     .layout = layout};
    VkPipeline pipeline;
    check(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &p, NULL, &pipeline), "vkCreateComputePipelines");
    vkDestroyShaderModule(device, module, NULL);
    return pipeline;
}

static void dispatch(VkPipeline pipeline, const void *push, uint32_t size, uint32_t x, uint32_t y, uint32_t z) {
    VkCommandBufferBeginInfo b = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    check(vkBeginCommandBuffer(commands, &b), "vkBeginCommandBuffer");
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
    if (size) vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, size, push);
    vkCmdDispatch(commands, x, y, z);
    VkMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                               .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                         1, &barrier, 0, NULL, 0, NULL);
    check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
    VkSubmitInfo s = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &commands};
    check(vkQueueSubmit(queue, 1, &s, VK_NULL_HANDLE), "vkQueueSubmit");
    check(vkQueueWaitIdle(queue), "vkQueueWaitIdle");
}

/* Set for the current shader. */
static int differs;

static uint64_t random_word(void) {
    static uint64_t s = 0x9e3779b97f4a7c15;
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
}

/* Zeros, infinities, both kinds of NaN, subnormals, the largest number and
 * the limits of the integer types. */
static const uint32_t singles[16] = {
    0x00000000, 0x80000000, 0x3f800000, 0x4f000000, 0x7f800000, 0xff800000, 0x7fc01234, 0xffa00001,
    0x00000001, 0x807fffff, 0x7f7fffff, 0x4effffff, 0xcf000001, 0x4f800000, 0x5f000000, 0x5f800000};

/* The same for F64. */
static const uint64_t doubles[16] = {
    0, 1ull << 63, 0x3ff0000000000000, 0x41e0000000000000, 0x7ff0000000000000, 0xfff0000000000000,
    0x7ff8000000001234, 0xfff4000000000001, 1, 0x800fffffffffffff, 0x7fefffffffffffff, 0x41dfffffffffffff,
    0xc1e0000000200000, 0x41f0000000000000, 0x43e0000000000000, 0x43f0000000000000};

/* Round 0 gives each row one pair of boundary values. Kernels on floats of
 * 32 or 64 bits have four such rounds, and two with numbers of similar size. */
static void prepare(int round, int floats) {
    static const uint64_t edges[8] = {0, 1, UINT64_MAX, INT64_MIN, INT64_MAX, 0x80000000, 37, 0xffffffff80000001};
    for (size_t i = 0; i < BYTES / 8; i++) initial[i] = random_word();
    for (int row = 0; row < ROWS && round == 0; row++) {
        initial[GUARD + row * WORDS] = edges[row % 8];
        initial[GUARD + row * WORDS + 1] = edges[row / 8];
    }
    for (int row = 0; row < ROWS && floats; row++) {
        uint64_t *word = initial + GUARD + row * WORDS;
        word[2] = edges[row % 8];
        word[3] = edges[row / 8];
        for (int i = 0; i < 2; i++) {
            int place = i ? row / 8 + round / 2 * 8 : row % 8 + round % 2 * 8;
            if (round < 4) word[i] = floats == 64 ? doubles[place] : singles[place];
            if (round == 5 && floats == 64)
                word[i] = (word[i] & 0x800fffffffffffff) | (1020 + (uint64_t)(row % 7)) << 52;
            if (round == 5 && floats == 32) word[i] = (word[i] & 0x80ffffff) | (0x3c000000 + (row % 7 << 24));
        }
    }
    memcpy(expected, initial, BYTES);
    memcpy(flushed, initial, BYTES);
    memcpy(mapped, initial, BYTES);
}

static void compare(const char *name, int round) {
    size_t first = 0, count = 0;
    for (size_t i = BYTES / 8; i-- > 0;)
        if (mapped[i] != expected[i]) first = i, count++;
    if (!count) return;
    fprintf(stderr, "%s, round %d, word %ld: %016lx, expected %016lx, was %016lx, %zu words differ\n", name, round,
            (long)first - GUARD, (unsigned long)mapped[first], (unsigned long)expected[first],
            (unsigned long)initial[first], count);
    if (!wanted) exit(1);
    differs = 1;
}

/* Vulkan lets a device keep subnormal numbers or treat them as zero, unless
 * it promises one. Versions of Mesa's driver differ. The first result that
 * tells decides what every later one of the same width has to match. */
static void choose_subnormals(int bits) {
    static int known[2], zero[2];
    int i = bits == 64;
    if (!memcmp(expected, flushed, BYTES)) return;
    if (!known[i]) {
        zero[i] = !memcmp(mapped, flushed, BYTES);
        known[i] = 1;
        printf("the driver %s subnormal numbers of %d bits\n", zero[i] ? "flushes" : "keeps", bits);
    }
    if (zero[i]) memcpy(expected, flushed, BYTES);
}

/* The fill kernel in C, so that one case does not rely on Armature at all. */
static void plain_fill(uint32_t id, uint64_t *data, uint32_t count, uint64_t seed) {
    if (id < count) ((uint32_t *)data)[id] = id * 3 + (uint32_t)seed;
}

/* The kernels of testing/spirv_work.coil in C. */
static void plain_product(float *data) {
    const float *a = data, *b = data + 2048;
    for (int i = 0; i < 64; i++)
        for (int j = 0; j < 64; j++) {
            float sum = 0;
            for (int k = 0; k < 32; k++) sum += a[32 * i + k] * b[64 * k + j];
            data[4096 + 64 * i + j] = sum;
        }
}

static void blur_row(const float *in, float *out) {
    for (int x = 0; x < 64; x++) {
        float sum = 0, weight = 0.5f;
        for (int far = 0; far < 8 && x + far < 64; far++) {
            float pixel = in[x + far];
            if (pixel < 0) return;
            sum += pixel * weight;
            weight *= 0.5f;
            if (pixel >= 0.875f) break;
        }
        out[x] = sum + in[x] * (weight + weight);
    }
}

static void plain_blur(float *data) {
    for (int y = 0; y < 64; y++) blur_row(data + 64 * y, data + 4096 + 64 * y);
}

/* Numbers from 0 to 1, and a few negative ones. */
static void run_work(const char *name, VkPipeline pipeline, Kernel native) {
    prepare(1, 0);
    float *in = (float *)(initial + GUARD), *want = (float *)(flushed + GUARD);
    for (int i = 0; i < ROWS * WORDS * 2; i++) {
        uint64_t w = random_word();
        in[i] = (float)(w & 0xffffff) * (w >> 56 ? 0x1p-24f : -0x1p-24f);
    }
    memcpy(expected, initial, BYTES);
    memcpy(flushed, initial, BYTES);
    memcpy(mapped, initial, BYTES);
    for (uint32_t id = 0; id < ROWS; id++) native(id, expected + GUARD, COUNT, 0);
    (strcmp(name, "work_blur") ? plain_product : plain_blur)(want);
    if (memcmp(expected, flushed, BYTES)) {
        fprintf(stderr, "wrong native %s\n", name);
        exit(1);
    }
    struct Push push = {address + GUARD * 8, COUNT, 0};
    dispatch(pipeline, &push, sizeof push, ROWS / 8, 1, 1);
    compare(name, 1);
}

static void run_grid(VkPipeline pipeline, Grid native) {
    prepare(1, 0);
    uint32_t *out = (uint32_t *)(expected + GUARD);
    for (uint32_t z = 0; z < 3; z++)
        for (uint32_t y = 0; y < 4; y++)
            for (uint32_t x = 0; x < 8; x++) {
                native(x, y, z, out);
                if (out[x + 8 * y + 32 * z] != (x | y << 8 | z << 16)) {
                    fprintf(stderr, "wrong native grid\n");
                    exit(1);
                }
            }
    uint64_t data = address + GUARD * 8;
    dispatch(pipeline, &data, sizeof data, 2, 2, 3);
    compare("grid", 1);
}

static void run_pair(VkPipeline pipeline, Pair native) {
    prepare(1, 0);
    uint64_t *left = expected + GUARD, *right = left + ROWS / 2 * WORDS;
    for (uint32_t id = 0; id < ROWS / 2; id++) native(id, left, right);
    dispatch(pipeline, NULL, 0, ROWS / 16, 1, 1);
    compare("pair", 1);
}

/* The invocations of one workgroup, as coroutines of this thread. */
static struct {
    ucontext_t host, member[MEMBERS];
    int current, done[MEMBERS];
    Member body;
    uint32_t group;
    uint64_t *data, shared[64 * MEMBERS];
    uint32_t words[64];
} team;

static void member_start(void) {
    team.body(team.current, team.group, team.data, team.shared, team.words);
    team.done[team.current] = 1;
}

static void member_wait(void) { swapcontext(&team.member[team.current], &team.host); }

/* Run up to the next barrier in turn, forward or backward. */
static void run_team(Member body, uint64_t *data, int backward) {
    static char stacks[MEMBERS][1 << 16];
    team.body = body;
    team.data = data;
    for (team.group = 0; team.group < ROWS / MEMBERS; team.group++) {
        for (int i = 0; i < 64 * MEMBERS; i++) team.shared[i] = random_word();
        for (int i = 0; i < 64; i++) team.words[i] = random_word();
        for (int i = 0; i < MEMBERS; i++) {
            team.done[i] = 0;
            getcontext(&team.member[i]);
            team.member[i].uc_stack.ss_sp = stacks[i];
            team.member[i].uc_stack.ss_size = sizeof stacks[i];
            team.member[i].uc_link = &team.host;
            makecontext(&team.member[i], member_start, 0);
        }
        while (!team.done[0]) {
            for (int i = 0; i < MEMBERS; i++) {
                team.current = backward ? MEMBERS - 1 - i : i;
                swapcontext(&team.host, &team.member[team.current]);
            }
            for (int i = 1; i < MEMBERS; i++)
                if (team.done[i] != team.done[0]) {
                    fprintf(stderr, "a barrier without the whole workgroup\n");
                    exit(1);
                }
        }
    }
}

static void run_group(const char *name, VkPipeline pipeline, Member native) {
    for (int round = 0; round < 3; round++) {
        prepare(round, 0);
        run_team(native, expected + GUARD, 0);
        run_team(native, flushed + GUARD, 1);
        if (memcmp(expected, flushed, BYTES)) {
            fprintf(stderr, "%s depends on the order of its invocations\n", name);
            exit(1);
        }
        uint64_t sum = 0;
        for (int row = 0; row < ROWS && !strcmp(name, "group_scan"); row++) {
            uint64_t *word = expected + GUARD + row * WORDS;
            sum = word[0] + (row % MEMBERS ? sum : 0);
            if (word[1] != sum) {
                fprintf(stderr, "wrong native prefix sum\n");
                exit(1);
            }
        }
        uint64_t data = address + GUARD * 8;
        dispatch(pipeline, &data, sizeof data, ROWS / MEMBERS, 1, 1);
        compare(name, round);
    }
}

int main(int argc, char **argv) {
    if (argc != 4 && argc != 5) return 2;
    wanted = argv[4];
    char path[4096], name[128];
    snprintf(path, sizeof path, "%s/reference.so", argv[1]);
    void *reference = dlopen(path, RTLD_NOW);
    if (!reference) {
        fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    *(void (**)(void))dlsym(reference, "next_invocation") = member_wait;
    open_instance();
    open_device();
    open_buffer();
    int line = 0, first = atoi(argv[2]), step = atoi(argv[3]), ran = 0, changed = 0, skipped = 0, different = 0;
    while (scanf("%127s", name) == 1) {
        if (line++ % step != first) continue;
        current = name;
        snprintf(path, sizeof path, "%s/%s.spv", argv[1], name);
        VkPipeline pipeline = open_pipeline(path);
        if (!pipeline) {
            skipped++;
            continue;
        }
        ran++;
        differs = 0;
        void *symbol = dlsym(reference, name);
        if (!symbol) {
            fprintf(stderr, "no native %s\n", name);
            return 1;
        }
        if (!strcmp(name, "grid")) {
            run_grid(pipeline, (Grid)symbol);
            changed++;
        } else if (!strcmp(name, "pair")) {
            run_pair(pipeline, (Pair)symbol);
            changed++;
        } else if (!strncmp(name, "work_", 5)) {
            run_work(name, pipeline, (Kernel)symbol);
            changed++;
        } else if (!strncmp(name, "group_", 6)) {
            run_group(name, pipeline, (Member)symbol);
            changed++;
        } else {
            int floats = !strncmp(name, "float_", 6) ? 32 : !strncmp(name, "double_", 7) ? 64 : 0;
            for (int round = 0; round < (floats ? 6 : 3); round++) {
                prepare(round, floats);
                struct Push push = {address + GUARD * 8, COUNT, random_word()};
                Kernel native = strcmp(name, "fill") ? (Kernel)symbol : plain_fill;
                for (uint32_t id = 0; id < ROWS; id++) native(id, expected + GUARD, push.count, push.seed);
                /* Flush results and inputs to zero. */
                unsigned mode = _mm_getcsr();
                _mm_setcsr(mode | 0x8040);
                for (uint32_t id = 0; id < ROWS; id++) native(id, flushed + GUARD, push.count, push.seed);
                _mm_setcsr(mode);
                struct BufferPush rest = {push.count, push.seed};
                int buffer = !strncmp(name, "buffer_", 7);
                dispatch(pipeline, buffer ? (void *)&rest : &push, buffer ? sizeof rest : sizeof push, ROWS / 8, 1, 1);
                choose_subnormals(floats == 64 ? 64 : 32);
                compare(name, round);
                if (round == 0) changed += memcmp(mapped, initial, BYTES) != 0;
            }
        }
        different += differs;
        vkDestroyPipeline(device, pipeline, NULL);
    }
    if (!ran || changed != ran) {
        fprintf(stderr, "%d of %d shaders wrote to memory\n", changed, ran);
        return 1;
    }
    printf("%d shaders match their native reference\n", ran - different);
    if (skipped) printf("%d skipped for a missing feature\n", skipped);
    if (different) printf("%d differ\n", different);
    return different != 0;
}
