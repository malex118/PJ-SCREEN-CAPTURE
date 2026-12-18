#pragma once
#include <FFGLSDK.h>
#include <cstdint>
#include <vector>

class CaptureService;

class ScreenCapture : public CFFGLPlugin
{
public:
	ScreenCapture();
	~ScreenCapture() override;

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int index, float value ) override;
	float GetFloatParameter( unsigned int index ) override;

private:
	ffglex::FFGLShader shader;
	ffglex::FFGLScreenQuad quad;
	GLuint tex = 0;
	int texW = 0, texH = 0;
	bool glReady = false;

	CaptureService* svc = nullptr;
	uint64_t serial = 0;
	std::vector<uint8_t> local;

	float pMonitor = 0.0f, pX = 0.0f, pY = 0.0f, pW = 1.0f, pH = 1.0f;
};
