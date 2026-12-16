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
#include <string>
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
	FFResult SetTextParameter( unsigned int index, const char* value ) override;
	char* GetTextParameter( unsigned int index ) override;

private:
	struct WindowEntry
	{
		HWND hwnd;
		std::wstring title;
	};

	void StartWorker();
	void StopWorker();
	void CaptureLoop();
	void CaptureMonitor( int monitor, int gen );
	void CaptureWindow( int source, const std::string& filter, int gen );
	HWND ResolveWindow( int source, const std::wstring& filter ) const;
	void PushFrame( const uint8_t* src, int w, int h, size_t pitch );

	// thread capture
	std::thread worker;
	std::atomic<bool> running{ false };
	std::atomic<int> sourceIdx{ 0 }; // 0..monitorCount-1 = monitor, sesudahnya = window
	std::atomic<int> configGen{ 0 }; // naik setiap kali sumber / teks pencarian berubah
	int monitorCount = 1;            // jumlah monitor yang terdeteksi saat plugin dimuat
	std::vector<WindowEntry> windows;// daftar window yang terbuka saat plugin dimuat

	// teks pencarian judul window
	std::mutex textMtx;
	std::string titleFilter; // dibaca thread capture
	std::string titleHost;   // dikembalikan ke host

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

	// parameter
	float pSource = 0.0f, pX = 0.0f, pY = 0.0f, pW = 1.0f, pH = 1.0f;
};
