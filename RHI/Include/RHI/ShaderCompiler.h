#pragma once

#include "Core/Blob.h"
#include "RHI/Shader.h"
#include "RHI/ShaderModel.h"

namespace alm::rhi::ShaderCompiler
{

struct CompilationResult
{
	alm::Blob CompiledBlob;
	std::vector<std::string> Dependencies;
};

CompilationResult Compile(const std::string& shaderName, ShaderType shaderType, const std::string_view srcCode,
	const std::wstring& includeFolder, const std::string& entryPoint, bool debugMode, const std::vector<std::string>& variant,
	ShaderModel model = ShaderModel::SM_6_6);

std::string GetToolchainString(alm::rhi::ShaderType shaderType, alm::rhi::ShaderModel model, const std::string& entryPoint,
	bool debugMode, const std::vector<std::string>& variant);

} // namespace alm::rhi::ShaderCompiler