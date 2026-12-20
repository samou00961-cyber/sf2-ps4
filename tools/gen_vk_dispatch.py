#!/usr/bin/env python3
"""Generate ps4/vk_ps4_dispatch.cpp from Mesa's vulkan_core.h + sf2recomp/VMA references."""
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
    # Never generate stubs for PFN-like macros or non-functions
    names.discard('vkGetInstanceProcAddr')
    names.discard('vkGetDeviceProcAddr')
    return sorted(names)

def parse_prototypes(vk_core_h):
    with open(vk_core_h, 'r', encoding='utf-8', errors='ignore') as f:
        text = f.read()
    # Match VKAPI_ATTR <ret> VKAPI_CALL <name>(<params>);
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
        # Remove array bounds when extracting identifier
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
    # Also include extra VMA/WSI functions we know might be invoked directly
    extra_names = {
        'vkCreateHeadlessSurfaceEXT',
        'vkDestroySurfaceKHR',
        'vkCreateImage',
        'vkDestroyImage',
        'vkBindImageMemory',
        'vkGetImageMemoryRequirements',
        'vkGetImageMemoryRequirements2',
        'vkGetImageMemoryRequirements2KHR',
        'vkGetBufferMemoryRequirements2',
        'vkGetBufferMemoryRequirements2KHR',
        'vkGetDeviceBufferMemoryRequirements',
        'vkGetDeviceImageMemoryRequirements',
        'vkGetPhysicalDeviceMemoryProperties2KHR',
        'vkBindBufferMemory2',
        'vkBindBufferMemory2KHR',
        'vkBindImageMemory2',
        'vkBindImageMemory2KHR',
        'vkMapMemory',
        'vkUnmapMemory',
        'vkFlushMappedMemoryRanges',
        'vkInvalidateMappedMemoryRanges',
        'vkEnumerateInstanceExtensionProperties',
        'vkEnumerateInstanceLayerProperties',
        'vkEnumerateDeviceLayerProperties',
        'vkCmdSetVertexInputEXT',
        'vkCreateDebugUtilsMessengerEXT',
        'vkDestroyDebugUtilsMessengerEXT',
        'vkGetDeviceFaultInfoEXT',
        'vkMapMemory2KHR',
        'vkUnmapMemory2KHR',
        'vkQueueSubmit',
        'vkQueueWaitIdle',
        'vkResetFences',
        'vkGetFenceStatus',
        'vkSignalSemaphore',
        'vkCmdBeginRenderPass',
        'vkCmdEndRenderPass',
        'vkCmdPipelineBarrier',
        'vkCmdSetStencilReference',
        'vkCmdSetStencilCompareMask',
        'vkCmdSetStencilWriteMask',
        'vkCmdSetLineWidth',
        'vkCmdSetDepthBounds',
        'vkCmdSetPrimitiveTopology',
        'vkCmdSetCullMode',
        'vkCmdSetFrontFace',
        'vkCmdSetDepthTestEnable',
        'vkCmdSetDepthWriteEnable',
        'vkCmdSetDepthCompareOp',
        'vkCmdSetStencilTestEnable',
        'vkCmdSetDepthBiasEnable',
        'vkCmdSetPrimitiveRestartEnable',
        'vkCmdSetRasterizerDiscardEnable',
        'vkCmdSetLogicOpEnableEXT',
        'vkCmdSetColorWriteMaskEXT',
        'vkCmdSetViewportWithCount',
        'vkCmdSetScissorWithCount',
        'vkCmdSetVertexInputEXT',
        'vkDestroyDevice',
        'vkDestroyInstance',
        'vkDestroyPipelineCache',
        'vkDestroyPipelineLayout',
        'vkDestroyDescriptorSetLayout',
        'vkDestroyDescriptorPool',
        'vkDestroyShaderModule',
        'vkDestroySampler',
        'vkDestroySemaphore',
        'vkDestroyQueryPool',
        'vkFreeCommandBuffers',
        'vkFreeDescriptorSets',
    }
    needed = set(find_vk_functions([sf2_vk_dir], [vma_h])) | extra_names
    protos = parse_prototypes(vk_core_h)

    global_funcs = {
        'vkCreateInstance',
        'vkEnumerateInstanceExtensionProperties',
        'vkEnumerateInstanceLayerProperties',
        'vkEnumerateInstanceVersion',
    }

    lines = [
        '// Auto-generated by tools/gen_vk_dispatch.py — do not edit by hand.',
        '#include <atomic>',
        '#include <cstdio>',
        '#include <cstring>',
        '#include <vulkan/vulkan.h>',
        '#include "ps4_vk_wsi.h"',
        '',
        'static std::atomic<VkInstance> g_ps4_vk_inst{VK_NULL_HANDLE};',
        'static std::atomic<VkDevice> g_ps4_vk_dev{VK_NULL_HANDLE};',
        'static PFN_vkGetInstanceProcAddr g_ps4_gipa = nullptr;',
        'static PFN_vkGetDeviceProcAddr g_ps4_gdpa = nullptr;',
        '',
        'static inline PFN_vkGetInstanceProcAddr get_gipa() {',
        '    if (!g_ps4_gipa) {',
        '        g_ps4_gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(ps4kit::vk_get_instance_proc_addr());',
        '    }',
        '    return g_ps4_gipa;',
        '}',
        '',
        'extern "C" {',
        '',
        'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* pName) {',
        '    if (!pName) return nullptr;',
        '    auto gipa = get_gipa();',
        '    return gipa ? gipa(instance, pName) : nullptr;',
        '}',
        '',
        'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char* pName) {',
        '    if (!pName) return nullptr;',
        '    if (g_ps4_gdpa && device) {',
        '        return g_ps4_gdpa(device, pName);',
        '    }',
        '    VkInstance inst = g_ps4_vk_inst.load(std::memory_order_acquire);',
        '    auto gipa = get_gipa();',
        '    if (!gipa) return nullptr;',
        '    if (inst && device) {',
        '        auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(inst, "vkGetDeviceProcAddr"));',
        '        if (gdpa) return gdpa(device, pName);',
        '    }',
        '    return gipa(inst, pName);',
        '}',
        '',
    ]

    missing = []
    emitted = 0
    for name in sorted(needed):
        if name not in protos:
            missing.append(name)
            continue
        ret, raw_params = protos[name]
        params = split_params(raw_params)
        sig_params = raw_params if raw_params else 'void'
        arg_names = ', '.join(a for _, a in params)
        first_type = params[0][0] if params else ''
        is_global = name in global_funcs
        is_dev = (not is_global) and (
            first_type.startswith('VkDevice ')
            or first_type.startswith('VkQueue ')
            or first_type.startswith('VkCommandBuffer ')
        )

        lines.append(f'VKAPI_ATTR {ret} VKAPI_CALL {name}({sig_params}) {{')
        lines.append(f'    static PFN_{name} fn = nullptr;')
        lines.append(f'    if (!fn) {{')
        if is_global:
            lines.append(f'        fn = reinterpret_cast<PFN_{name}>(vkGetInstanceProcAddr(VK_NULL_HANDLE, "{name}"));')
        elif is_dev:
            lines.append(f'        VkDevice d = g_ps4_vk_dev.load(std::memory_order_acquire);')
            lines.append(f'        fn = reinterpret_cast<PFN_{name}>(vkGetDeviceProcAddr(d, "{name}"));')
            lines.append(f'        if (!fn) fn = reinterpret_cast<PFN_{name}>(vkGetInstanceProcAddr(g_ps4_vk_inst.load(std::memory_order_acquire), "{name}"));')
        else:
            lines.append(f'        fn = reinterpret_cast<PFN_{name}>(vkGetInstanceProcAddr(g_ps4_vk_inst.load(std::memory_order_acquire), "{name}"));')
        lines.append('    }')
        lines.append('    if (!fn) {')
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
            lines.append('        g_ps4_gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(vkGetInstanceProcAddr(*pInstance, "vkGetDeviceProcAddr"));')
            lines.append('    }')
            lines.append('    return r;')
        elif name == 'vkCreateDevice':
            lines.append(f'    VkResult r = fn({arg_names});')
            lines.append('    if (r == VK_SUCCESS && pDevice && *pDevice) {')
            lines.append('        g_ps4_vk_dev.store(*pDevice, std::memory_order_release);')
            lines.append('    }')
            lines.append('    return r;')
        elif ret == 'void':
            lines.append(f'    fn({arg_names});')
        else:
            lines.append(f'    return fn({arg_names});')
        lines.append('}')
        lines.append('')
        emitted += 1

    lines.append('} // extern "C"')
    os.makedirs(os.path.dirname(out_cpp), exist_ok=True)
    with open(out_cpp, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    print(f"Generated {out_cpp}: {emitted} functions (skipped {len(missing)}: {missing[:10]})")

if __name__ == '__main__':
    main()
