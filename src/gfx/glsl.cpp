// GLSL to SPIR-V on the phone, for Vulkan 1.1. A thin C interface over glslang.
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>

#include <cstdint>
#include <cstdio>
#include <vector>

extern "C" int nw_glsl_to_spirv(const char *source, int fragment, uint32_t **words, size_t *count, char *error,
                                 size_t error_size)
{
    static bool started = false;
    if (!started) {
        glslang::InitializeProcess();
        started = true;
    }
    EShLanguage stage = fragment ? EShLangFragment : EShLangVertex;
    glslang::TShader shader(stage);
    shader.setStrings(&source, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
    if (!shader.parse(GetDefaultResources(), 450, false, EShMsgDefault)) {
        std::snprintf(error, error_size, "%s", shader.getInfoLog());
        return 1;
    }
    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(EShMsgDefault)) {
        std::snprintf(error, error_size, "%s", program.getInfoLog());
        return 1;
    }
    std::vector<unsigned int> spirv;
    glslang::GlslangToSpv(*program.getIntermediate(stage), spirv);
    *count = spirv.size();
    *words = new uint32_t[spirv.size()];
    for (size_t i = 0; i < spirv.size(); i++) {
        (*words)[i] = spirv[i];
    }
    return 0;
}

extern "C" void nw_glsl_free(uint32_t *words)
{
    delete[] words;
}
