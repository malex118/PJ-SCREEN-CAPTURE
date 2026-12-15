#pragma once
// Header Windows/Direct3D HARUS di-include SEBELUM FFGLSDK.h.
// FFGL.h mendefinisikan NOMSG/NOUSER dll sebelum memanggil windows.h, sehingga
// tipe MSG/LPMSG hilang dan d3d11.h gagal dikompilasi jika di-include sesudahnya.
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <FFGLSDK.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>
#include <cstdint>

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
	void StartWorker();
	void StopWorker();
	void CaptureLoop();

	// thread capture (DXGI Desktop Duplication)
	std::thread worker;
	std::atomic<bool> running{ false };
	std::atomic<int> monitorIdx{ 0 };

	// frame terbaru (dibagi antara thread capture dan thread render)
	std::mutex mtx;
	std::vector<uint8_t> frame;
	int frameW = 0, frameH = 0;
	bool frameNew = false;

	// OpenGL
	ffglex::FFGLShader shader;
	ffglex::FFGLScreenQuad quad;
	GLuint tex = 0;
	int texW = 0, texH = 0;

	// parameter 0..1
	float pMonitor = 0.0f, pX = 0.0f, pY = 0.0f, pW = 1.0f, pH = 1.0f;
};
