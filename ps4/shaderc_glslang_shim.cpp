#include "shaderc/shaderc.h"

#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#include <pthread.h>
#include <stdlib.h>
#include <string>
#include <vector>

struct shaderc_compiler {
    int ok;
};

struct shaderc_compile_options {
    shaderc_target_env target_env = shaderc_target_env_vulkan;
    uint32_t target_version = shaderc_env_version_vulkan_1_3;
    shaderc_optimization_level opt_level = shaderc_optimization_level_zero;
};

struct shaderc_compilation_result {
    shaderc_compilation_status status = shaderc_compilation_status_internal_error;
    std::vector<uint32_t> words;
    std::string error_msg;
};

static pthread_once_t g_glslang_once = PTHREAD_ONCE_INIT;
static int g_glslang_ready = 0;

static void init_glslang_once(void) {
    g_glslang_ready = glslang_initialize_process();
}

static glslang_stage_t to_glslang_stage(shaderc_shader_kind kind) {
    switch (kind) {
    case shaderc_vertex_shader: return GLSLANG_STAGE_VERTEX;
    case shaderc_fragment_shader: return GLSLANG_STAGE_FRAGMENT;
    case shaderc_compute_shader: return GLSLANG_STAGE_COMPUTE;
    case shaderc_geometry_shader: return GLSLANG_STAGE_GEOMETRY;
    case shaderc_tess_control_shader: return GLSLANG_STAGE_TESSCONTROL;
    case shaderc_tess_evaluation_shader: return GLSLANG_STAGE_TESSEVALUATION;
    default: return GLSLANG_STAGE_COUNT;
    }
}

static glslang_target_client_version_t to_vulkan_version(uint32_t ver) {
    switch (ver) {
    case shaderc_env_version_vulkan_1_0: return GLSLANG_TARGET_VULKAN_1_0;
    case shaderc_env_version_vulkan_1_1: return GLSLANG_TARGET_VULKAN_1_1;
    case shaderc_env_version_vulkan_1_2: return GLSLANG_TARGET_VULKAN_1_2;
    case shaderc_env_version_vulkan_1_3:
    default: return GLSLANG_TARGET_VULKAN_1_3;
    }
}

static glslang_target_language_version_t to_spv_version(uint32_t ver) {
    switch (ver) {
    case shaderc_env_version_vulkan_1_0: return GLSLANG_TARGET_SPV_1_0;
    case shaderc_env_version_vulkan_1_1: return GLSLANG_TARGET_SPV_1_3;
    case shaderc_env_version_vulkan_1_2: return GLSLANG_TARGET_SPV_1_5;
    case shaderc_env_version_vulkan_1_3:
    default: return GLSLANG_TARGET_SPV_1_6;
    }
}

extern "C" {

shaderc_compiler_t shaderc_compiler_initialize(void) {
    pthread_once(&g_glslang_once, init_glslang_once);
    if (!g_glslang_ready) return nullptr;
    auto *c = new shaderc_compiler{1};
    return c;
}

void shaderc_compiler_release(shaderc_compiler_t compiler) {
    delete compiler;
}

shaderc_compile_options_t shaderc_compile_options_initialize(void) {
    return new shaderc_compile_options();
}

void shaderc_compile_options_release(shaderc_compile_options_t options) {
    delete options;
}

void shaderc_compile_options_set_target_env(shaderc_compile_options_t options,
                                            shaderc_target_env target,
                                            uint32_t version) {
    if (!options) return;
    options->target_env = target;
    options->target_version = version;
}

void shaderc_compile_options_set_optimization_level(shaderc_compile_options_t options,
                                                    shaderc_optimization_level level) {
    if (!options) return;
    options->opt_level = level;
}

shaderc_compilation_result_t shaderc_compile_into_spv(
    const shaderc_compiler_t compiler,
    const char *source_text,
    size_t source_text_size,
    shaderc_shader_kind shader_kind,
    const char * /*input_file_name*/,
    const char * /*entry_point_name*/,
    const shaderc_compile_options_t additional_options) {
    auto *res = new shaderc_compilation_result();
    if (!compiler || !source_text) {
        res->status = shaderc_compilation_status_internal_error;
        res->error_msg = "invalid compiler or source";
        return res;
    }
    glslang_stage_t stage = to_glslang_stage(shader_kind);
    if (stage == GLSLANG_STAGE_COUNT) {
        res->status = shaderc_compilation_status_invalid_stage;
        res->error_msg = "unsupported shader stage";
        return res;
    }

    std::string src(source_text, source_text_size);
    uint32_t vk_ver = additional_options ? additional_options->target_version : shaderc_env_version_vulkan_1_3;

    glslang_input_t input = {};
    input.language = GLSLANG_SOURCE_GLSL;
    input.stage = stage;
    input.client = GLSLANG_CLIENT_VULKAN;
    input.client_version = to_vulkan_version(vk_ver);
    input.target_language = GLSLANG_TARGET_SPV;
    input.target_language_version = to_spv_version(vk_ver);
    input.code = src.c_str();
    input.default_version = 450;
    input.default_profile = GLSLANG_NO_PROFILE;
    input.force_default_version_and_profile = false;
    input.forward_compatible = false;
    input.messages = static_cast<glslang_messages_t>(GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT);
    input.resource = glslang_default_resource();

    glslang_shader_t *shader = glslang_shader_create(&input);
    if (!shader) {
        res->status = shaderc_compilation_status_internal_error;
        res->error_msg = "glslang_shader_create failed";
        return res;
    }

    if (!glslang_shader_preprocess(shader, &input)) {
        res->status = shaderc_compilation_status_compilation_error;
        const char *log = glslang_shader_get_info_log(shader);
        const char *dbg = glslang_shader_get_info_debug_log(shader);
        res->error_msg = (log ? log : "");
        if (dbg && *dbg) { res->error_msg += "\n"; res->error_msg += dbg; }
        glslang_shader_delete(shader);
        return res;
    }

    if (!glslang_shader_parse(shader, &input)) {
        res->status = shaderc_compilation_status_compilation_error;
        const char *log = glslang_shader_get_info_log(shader);
        const char *dbg = glslang_shader_get_info_debug_log(shader);
        res->error_msg = (log ? log : "");
        if (dbg && *dbg) { res->error_msg += "\n"; res->error_msg += dbg; }
        glslang_shader_delete(shader);
        return res;
    }

    glslang_program_t *program = glslang_program_create();
    if (!program) {
        res->status = shaderc_compilation_status_internal_error;
        res->error_msg = "glslang_program_create failed";
        glslang_shader_delete(shader);
        return res;
    }
    glslang_program_add_shader(program, shader);

    if (!glslang_program_link(program, GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT)) {
        res->status = shaderc_compilation_status_compilation_error;
        const char *log = glslang_program_get_info_log(program);
        const char *dbg = glslang_program_get_info_debug_log(program);
        res->error_msg = (log ? log : "");
        if (dbg && *dbg) { res->error_msg += "\n"; res->error_msg += dbg; }
        glslang_program_delete(program);
        glslang_shader_delete(shader);
        return res;
    }

    glslang_spv_options_t spv_opts = {};
    spv_opts.generate_debug_info = false;
    spv_opts.strip_debug_info = true;
    spv_opts.disable_optimizer = true;
    spv_opts.optimize_size = false;
    spv_opts.disassemble = false;
    spv_opts.validate = false;
    spv_opts.emit_nonsemantic_shader_debug_info = false;
    spv_opts.emit_nonsemantic_shader_debug_source = false;
    spv_opts.compile_only = false;

    glslang_program_SPIRV_generate_with_options(program, stage, &spv_opts);
    const char *msgs = glslang_program_SPIRV_get_messages(program);
    size_t nwords = glslang_program_SPIRV_get_size(program);
    if (nwords == 0) {
        res->status = shaderc_compilation_status_compilation_error;
        res->error_msg = msgs ? msgs : "empty SPIR-V output";
    } else {
        res->words.resize(nwords);
        glslang_program_SPIRV_get(program, res->words.data());
        res->status = shaderc_compilation_status_success;
        if (msgs && *msgs) res->error_msg = msgs;
    }

    glslang_program_delete(program);
    glslang_shader_delete(shader);
    return res;
}

shaderc_compilation_status shaderc_result_get_compilation_status(const shaderc_compilation_result_t result) {
    return result ? result->status : shaderc_compilation_status_null_result_object;
}

const char *shaderc_result_get_error_message(const shaderc_compilation_result_t result) {
    return (result) ? result->error_msg.c_str() : "";
}

size_t shaderc_result_get_length(const shaderc_compilation_result_t result) {
    return result ? result->words.size() * sizeof(uint32_t) : 0;
}

const char *shaderc_result_get_bytes(const shaderc_compilation_result_t result) {
    return (result && !result->words.empty()) ? reinterpret_cast<const char *>(result->words.data()) : nullptr;
}

void shaderc_result_release(shaderc_compilation_result_t result) {
    delete result;
}

} // extern "C"
