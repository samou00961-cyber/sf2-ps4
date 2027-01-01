#!/usr/bin/env python3
"""Generate thread-safe eager flat-table ps4/vk_ps4_dispatch.cpp from Mesa's vulkan_core.h."""
import os
import re
import sys

def find_vk_functions(search_dirs, extra_files):
    names = set()
    pat = re.compile(r'\b(vk[A-Z][A-Za-z0-9_]+)\s*\(')
    for d in search_dirs:
        for root, _, files in os.walk(d):
            for fn in files:
                if fn.endswith(('.c', '.cpp', '.h', '.inc')):
                    p = os.path.join(root, fn)
                    with open(p, 'r', encoding='utf-8', errors='ignore') as f:
                        for m in pat.finditer(f.read()):
                            names.add(m.group(1))
    for p in extra_files:
        if os.path.isfile(p):
            with open(p, 'r', encoding='utf-8', errors='ignore') as f:
                for m in pat.finditer(f.read()):
                    names.add(m.group(1))
    names.discard('vkGetInstanceProcAddr')
    names.discard('vkGetDeviceProcAddr')
    return sorted(names)

def parse_prototypes(vk_core_h):
    with open(vk_core_h, 'r', encoding='utf-8', errors='ignore') as f:
        text = f.read()
    pat = re.compile(
        r'VKAPI_ATTR\s+([A-Za-z0-9_\s\*]+?)\s+VKAPI_CALL\s+(vk[A-Z][A-Za-z0-9_]+)\s*\(([^;]*?)\)\s*;',
        re.DOTALL
    )
    protos = {}
    for m in pat.finditer(text):
        ret = ' '.join(m.group(1).split())
        name = m.group(2)
        raw_params = ' '.join(m.group(3).split())
        protos[name] = (ret, raw_params)
    return protos

def split_params(raw):
    if not raw or raw == 'void':
        return []
    parts = []
    depth = 0
    cur = []
    for ch in raw:
        if ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
        elif ch == ',' and depth == 0:
            parts.append(''.join(cur).strip())
            cur = []
            continue
        cur.append(ch)
    if cur:
        parts.append(''.join(cur).strip())
    out = []
    for p in parts:
        m = re.search(r'([A-Za-z_][A-Za-z0-9_]*)\s*(?:\[[^\]]*\])?$', p)
        if not m:
            raise RuntimeError(f"Cannot parse param: {p!r}")
        out.append((p, m.group(1)))
    return out

def main():
    if len(sys.argv) != 5:
        print("Usage: gen_vk_dispatch.py <vulkan_core.h> <sf2_vk_dir> <vma_h> <out_cpp>", file=sys.stderr)
        sys.exit(2)
    vk_core_h, sf2_vk_dir, vma_h, out_cpp = sys.argv[1:5]
    extra_names = {
        'vkCreateHeadlessSurfaceEXT', 'vkDestroySurfaceKHR',
        'vkCreateImage', 'vkDestroyImage', 'vkBindImageMemory',
        'vkGetImageMemoryRequirements', 'vkGetImageMemoryRequirements2', 'vkGetImageMemoryRequirements2KHR',
        'vkGetBufferMemoryRequirements2', 'vkGetBufferMemoryRequirements2KHR',
        'vkGetDeviceBufferMemoryRequirements', 'vkGetDeviceImageMemoryRequirements',
        'vkGetPhysicalDeviceMemoryProperties2KHR',
        'vkBindBufferMemory2', 'vkBindBufferMemory2KHR', 'vkBindImageMemory2', 'vkBindImageMemory2KHR',
        'vkMapMemory', 'vkUnmapMemory', 'vkFlushMappedMemoryRanges', 'vkInvalidateMappedMemoryRanges',
        'vkEnumerateInstanceExtensionProperties', 'vkEnumerateInstanceLayerProperties',
        'vkEnumerateDeviceLayerProperties', 'vkCmdSetVertexInputEXT',
        'vkCreateDebugUtilsMessengerEXT', 'vkDestroyDebugUtilsMessengerEXT',
        'vkGetDeviceFaultInfoEXT', 'vkMapMemory2KHR', 'vkUnmapMemory2KHR',
        'vkQueueSubmit', 'vkQueueWaitIdle', 'vkResetFences', 'vkGetFenceStatus', 'vkSignalSemaphore',
        'vkCmdBeginRenderPass', 'vkCmdEndRenderPass', 'vkCmdPipelineBarrier',
        'vkCmdSetStencilReference', 'vkCmdSetStencilCompareMask', 'vkCmdSetStencilWriteMask',
        'vkCmdSetLineWidth', 'vkCmdSetDepthBounds', 'vkCmdSetPrimitiveTopology',
        'vkCmdSetCullMode', 'vkCmdSetFrontFace', 'vkCmdSetDepthTestEnable',
        'vkCmdSetDepthWriteEnable', 'vkCmdSetDepthCompareOp', 'vkCmdSetStencilTestEnable',
        'vkCmdSetDepthBiasEnable', 'vkCmdSetPrimitiveRestartEnable', 'vkCmdSetRasterizerDiscardEnable',
        'vkCmdSetLogicOpEnableEXT', 'vkCmdSetColorWriteMaskEXT',
        'vkCmdSetViewportWithCount', 'vkCmdSetScissorWithCount',
        'vkDestroyDevice', 'vkDestroyInstance', 'vkDestroyPipelineCache',
        'vkDestroyPipelineLayout', 'vkDestroyDescriptorSetLayout', 'vkDestroyDescriptorPool',
        'vkDestroyShaderModule', 'vkDestroySampler', 'vkDestroySemaphore',
        'vkDestroyQueryPool', 'vkFreeCommandBuffers', 'vkFreeDescriptorSets',
    }
    needed = set(find_vk_functions([sf2_vk_dir], [vma_h])) | extra_names
    protos = parse_prototypes(vk_core_h)

    global_funcs = {
        'vkCreateInstance',
        'vkEnumerateInstanceExtensionProperties',
        'vkEnumerateInstanceLayerProperties',
        'vkEnumerateInstanceVersion',
    }

    entries = []
    missing = []
    for name in sorted(needed):
        if name not in protos:
            missing.append(name)
            continue
        ret, raw_params = protos[name]
        params = split_params(raw_params)
        first_type = params[0][0] if params else ''
        is_global = name in global_funcs
        is_dev = (not is_global) and (
            first_type.startswith('VkDevice ')
            or first_type.startswith('VkQueue ')
            or first_type.startswith('VkCommandBuffer ')
        )
        entries.append((name, ret, raw_params, params, is_global, is_dev))

    lines = [
        '// Auto-generated by tools/gen_vk_dispatch.py — thread-safe eager flat dispatch table.',
        '#include <atomic>',
        '#include <cstdio>',
        '#include <cstring>',
        '#include <vulkan/vulkan.h>',
        '#include "ps4_vk_wsi.h"',
        '',
        'static std::atomic<VkInstance> g_ps4_vk_inst{VK_NULL_HANDLE};',
        'static std::atomic<VkDevice> g_ps4_vk_dev{VK_NULL_HANDLE};',
        'static std::atomic<PFN_vkGetInstanceProcAddr> g_ps4_gipa{nullptr};',
        'static std::atomic<PFN_vkGetDeviceProcAddr> g_ps4_gdpa{nullptr};',
        '',
        'static inline PFN_vkGetInstanceProcAddr get_gipa() {',
        '    auto p = g_ps4_gipa.load(std::memory_order_acquire);',
        '    if (__builtin_expect(!p, 0)) {',
        '        p = reinterpret_cast<PFN_vkGetInstanceProcAddr>(ps4kit::vk_get_instance_proc_addr());',
        '        g_ps4_gipa.store(p, std::memory_order_release);',
        '    }',
        '    return p;',
        '}',
        '',
        'struct VkPs4Dispatch {',
    ]
    for name, *_ in entries:
        lines.append(f'    PFN_{name} pfn_{name} = nullptr;')
    lines.append('};')
    lines.append('static VkPs4Dispatch g_vk_dt;')
    lines.append('')
    lines.append('static void resolve_instance_table(VkInstance inst) {')
    lines.append('    auto gipa = get_gipa();')
    lines.append('    if (!gipa || !inst) return;')
    for name, _, _, _, is_global, is_dev in entries:
        if not is_global and not is_dev:
            lines.append(f'    g_vk_dt.pfn_{name} = reinterpret_cast<PFN_{name}>(gipa(inst, "{name}"));')
    lines.append('}')
    lines.append('')
    lines.append('static void resolve_device_table(VkDevice dev) {')
    lines.append('    auto gipa = get_gipa();')
    lines.append('    auto gdpa = g_ps4_gdpa.load(std::memory_order_acquire);')
    lines.append('    VkInstance inst = g_ps4_vk_inst.load(std::memory_order_acquire);')
    lines.append('    if (!dev) return;')
    for name, _, _, _, is_global, is_dev in entries:
        if is_dev:
            lines.append(f'    g_vk_dt.pfn_{name} = gdpa ? reinterpret_cast<PFN_{name}>(gdpa(dev, "{name}")) : nullptr;')
            lines.append(f'    if (!g_vk_dt.pfn_{name} && gipa) g_vk_dt.pfn_{name} = reinterpret_cast<PFN_{name}>(gipa(inst, "{name}"));')
    lines.append('}')
    lines.append('')
    lines.append('extern "C" {')
    lines.append('')
    lines.append('VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* pName) {')
    lines.append('    if (!pName) return nullptr;')
    lines.append('    auto gipa = get_gipa();')
    lines.append('    return gipa ? gipa(instance, pName) : nullptr;')
    lines.append('}')
    lines.append('')
    lines.append('VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char* pName) {')
    lines.append('    if (!pName) return nullptr;')
    lines.append('    auto gdpa = g_ps4_gdpa.load(std::memory_order_acquire);')
    lines.append('    if (gdpa && device) return gdpa(device, pName);')
    lines.append('    VkInstance inst = g_ps4_vk_inst.load(std::memory_order_acquire);')
    lines.append('    auto gipa = get_gipa();')
    lines.append('    if (!gipa) return nullptr;')
    lines.append('    if (inst && device) {')
    lines.append('        gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(inst, "vkGetDeviceProcAddr"));')
    lines.append('        if (gdpa) { g_ps4_gdpa.store(gdpa, std::memory_order_release); return gdpa(device, pName); }')
    lines.append('    }')
    lines.append('    return gipa(inst, pName);')
    lines.append('}')
    lines.append('')

    for name, ret, raw_params, params, is_global, is_dev in entries:
        sig_params = raw_params if raw_params else 'void'
        arg_names = ', '.join(a for _, a in params)
        lines.append(f'VKAPI_ATTR {ret} VKAPI_CALL {name}({sig_params}) {{')
        lines.append(f'    PFN_{name} fn = g_vk_dt.pfn_{name};')
        if is_global:
            lines.append(f'    if (__builtin_expect(!fn, 0)) {{')
            lines.append(f'        fn = reinterpret_cast<PFN_{name}>(vkGetInstanceProcAddr(VK_NULL_HANDLE, "{name}"));')
            lines.append(f'        g_vk_dt.pfn_{name} = fn;')
            lines.append(f'    }}')
        lines.append('    if (__builtin_expect(!fn, 0)) {')
        lines.append(f'        fprintf(stderr, "[vk-ps4] unresolved symbol: {name}\\n");')
        if ret == 'void':
            lines.append('        return;')
        elif ret == 'VkResult':
            lines.append('        return VK_ERROR_EXTENSION_NOT_PRESENT;')
        else:
            lines.append(f'        return static_cast<{ret}>(0);')
        lines.append('    }')

        if name == 'vkCreateInstance':
            lines.append(f'    VkResult r = fn({arg_names});')
            lines.append('    if (r == VK_SUCCESS && pInstance && *pInstance) {')
            lines.append('        g_ps4_vk_inst.store(*pInstance, std::memory_order_release);')
            lines.append('        g_ps4_gdpa.store(reinterpret_cast<PFN_vkGetDeviceProcAddr>(vkGetInstanceProcAddr(*pInstance, "vkGetDeviceProcAddr")), std::memory_order_release);')
            lines.append('        resolve_instance_table(*pInstance);')
            lines.append('    }')
            lines.append('    return r;')
        elif name == 'vkCreateDevice':
            lines.append(f'    VkResult r = fn({arg_names});')
            lines.append('    if (r == VK_SUCCESS && pDevice && *pDevice) {')
            lines.append('        resolve_device_table(*pDevice);')
            lines.append('        g_ps4_vk_dev.store(*pDevice, std::memory_order_release);')
            lines.append('    }')
            lines.append('    return r;')
        elif ret == 'void':
            lines.append(f'    fn({arg_names});')
        else:
            lines.append(f'    return fn({arg_names});')
        lines.append('}')
        lines.append('')

    lines.append('} // extern "C"')
    os.makedirs(os.path.dirname(out_cpp), exist_ok=True)
    with open(out_cpp, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    print(f"Generated {out_cpp}: {len(entries)} functions (skipped {len(missing)}: {missing[:10]})")

if __name__ == '__main__':
    main()
