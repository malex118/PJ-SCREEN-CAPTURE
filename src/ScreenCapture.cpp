// windows.h harus lengkap (tanpa LEAN_AND_MEAN/NOUSER) supaya d3d11.h/ocidl.h menemukan tipe MSG
#ifdef WIN32_LEAN_AND_MEAN
#undef WIN32_LEAN_AND_MEAN
#endif
#ifdef NOUSER
#undef NOUSER
#endif
#include <windows.h>
#include "ScreenCapture.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <thread>

using namespace ffglex;
using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------- log
// File log: %TEMP%\PJP_ScreenCapture_log.txt
static void Log( const char* fmt, ... )
{
	static std::mutex m;
	std::lock_guard<std::mutex> l( m );
	char path[MAX_PATH];
	DWORD n = GetTempPathA( MAX_PATH, path );
	if( n == 0 || n > MAX_PATH - 40 ) return;
	strcat_s( path, "PJP_ScreenCapture_log.txt" );
	FILE* f = nullptr;
	if( fopen_s( &f, path, "a" ) != 0 || !f ) return;
	SYSTEMTIME t;
	GetLocalTime( &t );
	fprintf( f, "%02d:%02d:%02d.%03d [%lu] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentThreadId() );
	va_list a;
	va_start( a, fmt );
	vfprintf( f, fmt, a );
	va_end( a );
	fputc( '\n', f );
	fclose( f );
}

// ---------------------------------------------------------------- capture service
// Satu thread capture dipakai bersama oleh semua instance plugin
// (Resolume membuat beberapa instance: preview, output, thumbnail).
struct OutputTarget
{
	ComPtr<IDXGIAdapter1> adapter;
	ComPtr<IDXGIOutput> output;
};

static std::vector<OutputTarget> ListOutputs()
{
	std::vector<OutputTarget> r;
	ComPtr<IDXGIFactory1> f;
	if( FAILED( CreateDXGIFactory1( IID_PPV_ARGS( &f ) ) ) ) return r;
	for( UINT a = 0;; a++ )
	{
		ComPtr<IDXGIAdapter1> ad;
		if( f->EnumAdapters1( a, &ad ) == DXGI_ERROR_NOT_FOUND ) break;
		for( UINT o = 0;; o++ )
		{
			ComPtr<IDXGIOutput> out;
			if( ad->EnumOutputs( o, &out ) == DXGI_ERROR_NOT_FOUND ) break;
			r.push_back( { ad, out } );
		}
	}
	return r;
}

class CaptureService
{
public:
	static CaptureService* Acquire()
	{
		std::lock_guard<std::mutex> l( gMutex );
		if( !gInst ) gInst = new CaptureService();
		gInst->refs++;
		return gInst;
	}
	static void Release()
	{
		std::lock_guard<std::mutex> l( gMutex );
		if( gInst && --gInst->refs <= 0 )
		{
			delete gInst;
			gInst = nullptr;
		}
	}

	void SetMonitor( int i ) { monitorIdx = i; }

	// Copy frame terbaru kalau lebih baru dari 'serial'
	bool Fetch( uint64_t& serial, std::vector<uint8_t>& out, int& w, int& h )
	{
		std::lock_guard<std::mutex> l( mtx );
		if( frameSerial == serial || frameW == 0 ) return false;
		out = frame;
		w = frameW;
		h = frameH;
		serial = frameSerial;
		return true;
	}

private:
	CaptureService()
	{
		running = true;
		worker = std::thread( [this]() {
			try { Loop(); }
			catch( ... ) { Log( "exception di thread capture" ); }
		} );
	}
	~CaptureService()
	{
		running = false;
		if( worker.joinable() ) worker.join();
		Log( "capture thread berhenti" );
	}

	void Loop()
	{
		Log( "capture thread mulai" );
		while( running )
		{
			const int want = monitorIdx;
			auto list = ListOutputs();
			if( list.empty() ) { Log( "tidak ada output DXGI" ); Sleep( 1000 ); continue; }
			const int idx = std::min( want, (int)list.size() - 1 );

			ComPtr<ID3D11Device> dev;
			ComPtr<ID3D11DeviceContext> ctx;
			HRESULT hr = D3D11CreateDevice( list[idx].adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
			                                nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx );
			if( FAILED( hr ) ) { Log( "D3D11CreateDevice gagal 0x%08X", (unsigned)hr ); Sleep( 1000 ); continue; }

			ComPtr<IDXGIOutput1> out1;
			if( FAILED( list[idx].output.As( &out1 ) ) ) { Log( "IDXGIOutput1 tidak ada" ); Sleep( 1000 ); continue; }

			ComPtr<IDXGIOutputDuplication> dupl;
			hr = out1->DuplicateOutput( dev.Get(), &dupl );
			if( FAILED( hr ) ) { Log( "DuplicateOutput gagal 0x%08X (monitor %d)", (unsigned)hr, idx ); Sleep( 1000 ); continue; }
			Log( "capture aktif di monitor %d", idx );

			ComPtr<ID3D11Texture2D> staging;
			UINT stW = 0, stH = 0;

			while( running && want == monitorIdx )
			{
				DXGI_OUTDUPL_FRAME_INFO info = {};
				ComPtr<IDXGIResource> res;
				hr = dupl->AcquireNextFrame( 50, &info, &res );
				if( hr == DXGI_ERROR_WAIT_TIMEOUT ) continue;
				if( FAILED( hr ) ) { Log( "AcquireNextFrame 0x%08X, buat ulang", (unsigned)hr ); break; }

				if( info.LastPresentTime.QuadPart == 0 ) { dupl->ReleaseFrame(); continue; }

				ComPtr<ID3D11Texture2D> src;
				res.As( &src );
				D3D11_TEXTURE2D_DESC d;
				src->GetDesc( &d );

				if( !staging || d.Width != stW || d.Height != stH )
				{
					D3D11_TEXTURE2D_DESC sd = d;
					sd.Usage = D3D11_USAGE_STAGING;
					sd.BindFlags = 0;
					sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
					sd.MiscFlags = 0;
					staging.Reset();
					if( FAILED( dev->CreateTexture2D( &sd, nullptr, &staging ) ) ) { dupl->ReleaseFrame(); break; }
					stW = d.Width;
					stH = d.Height;
					Log( "frame %ux%u format %d", stW, stH, (int)d.Format );
				}

				ctx->CopyResource( staging.Get(), src.Get() );
				dupl->ReleaseFrame();

				D3D11_MAPPED_SUBRESOURCE m;
				if( SUCCEEDED( ctx->Map( staging.Get(), 0, D3D11_MAP_READ, 0, &m ) ) )
				{
					{
						std::lock_guard<std::mutex> l( mtx );
						frame.resize( (size_t)stW * stH * 4 );
						for( UINT y = 0; y < stH; y++ )
							memcpy( &frame[(size_t)y * stW * 4], (uint8_t*)m.pData + (size_t)y * m.RowPitch, (size_t)stW * 4 );
						frameW = (int)stW;
						frameH = (int)stH;
						frameSerial++;
					}
					ctx->Unmap( staging.Get(), 0 );
				}
			}
		}
	}

	static inline std::mutex gMutex;
	static inline CaptureService* gInst = nullptr;

	int refs = 0;
	std::thread worker;
	std::atomic<bool> running{ false };
	std::atomic<int> monitorIdx{ 0 };
	std::mutex mtx;
	std::vector<uint8_t> frame;
	int frameW = 0, frameH = 0;
	uint64_t frameSerial = 0;
};

// ---------------------------------------------------------------- plugin
static CFFGLPluginInfo PluginInfo(
	PluginFactory<ScreenCapture>,
	"PJSC",
	"PJP Screen Capture",
	2, 1,
	1, 1,
	FF_SOURCE,
	"Live screen capture (DXGI Desktop Duplication)",
	"Putra Jaya Production" );

static const char vertexShader[] = R"(#version 410 core
layout( location = 0 ) in vec4 vPosition;
layout( location = 1 ) in vec2 vUV;
out vec2 uv;
void main() { gl_Position = vPosition; uv = vUV; }
)";

static const char fragShader[] = R"(#version 410 core
uniform sampler2D inputTexture;
uniform vec2 cropPos;
uniform vec2 cropSize;
in vec2 uv;
out vec4 fragColor;
void main()
{
	vec2 t = vec2( cropPos.x + uv.x * cropSize.x,
	               cropPos.y + ( 1.0 - uv.y ) * cropSize.y );
	fragColor = vec4( texture( inputTexture, t ).rgb, 1.0 );
}
)";

ScreenCapture::ScreenCapture()
{
	Log( "ScreenCapture dibuat" );
	SetMinInputs( 0 );
	SetMaxInputs( 0 );
	SetParamInfof( 0, "Monitor", FF_TYPE_STANDARD ); // 0=Mon1, 0.25=Mon2, 0.5=Mon3, 0.75=Mon4
	SetParamInfof( 1, "X",       FF_TYPE_STANDARD );
	SetParamInfof( 2, "Y",       FF_TYPE_STANDARD );
	SetParamInfof( 3, "Lebar",   FF_TYPE_STANDARD );
	SetParamInfof( 4, "Tinggi",  FF_TYPE_STANDARD );
}

ScreenCapture::~ScreenCapture()
{
	Log( "ScreenCapture dihapus" );
}

FFResult ScreenCapture::InitGL( const FFGLViewportStruct* vp )
{
	try
	{
		Log( "InitGL" );
		if( !shader.Compile( vertexShader, fragShader ) ) { Log( "shader gagal compile" ); return FF_FAIL; }
		if( !quad.Initialise() ) { Log( "quad gagal" ); return FF_FAIL; }
		glGenTextures( 1, &tex );
		glReady = true;
		return CFFGLPlugin::InitGL( vp );
	}
	catch( ... ) { Log( "exception di InitGL" ); return FF_FAIL; }
}

FFResult ScreenCapture::ProcessOpenGL( ProcessOpenGLStruct* )
{
	try
	{
		if( !glReady ) return FF_SUCCESS;

		// thread capture baru jalan saat frame pertama diminta (bukan saat plugin hanya di-scan)
		if( !svc )
		{
			svc = CaptureService::Acquire();
			Log( "service di-acquire" );
		}
		svc->SetMonitor( std::min( 3, (int)( pMonitor * 4.0f ) ) );

		int w = 0, h = 0;
		const bool got = svc->Fetch( serial, local, w, h );

		GLint prevActive = 0, prevTex = 0, prevAlign = 4;
		glGetIntegerv( GL_ACTIVE_TEXTURE, &prevActive );
		glActiveTexture( GL_TEXTURE0 );
		glGetIntegerv( GL_TEXTURE_BINDING_2D, &prevTex );
		glGetIntegerv( GL_UNPACK_ALIGNMENT, &prevAlign );

		if( got )
		{
			glBindTexture( GL_TEXTURE_2D, tex );
			glPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
			if( w != texW || h != texH )
			{
				texW = w;
				texH = h;
				glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, local.data() );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
			}
			else
			{
				glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, w, h, GL_BGRA, GL_UNSIGNED_BYTE, local.data() );
			}
		}

		if( texW > 0 )
		{
			ScopedShaderBinding shaderBinding( shader.GetGLID() );
			glBindTexture( GL_TEXTURE_2D, tex );
			shader.Set( "inputTexture", 0 );
			shader.Set( "cropPos", pX, pY );
			shader.Set( "cropSize", std::max( 0.02f, pW ), std::max( 0.02f, pH ) );
			quad.Draw();
		}

		glBindTexture( GL_TEXTURE_2D, (GLuint)prevTex );
		glActiveTexture( (GLenum)prevActive );
		glPixelStorei( GL_UNPACK_ALIGNMENT, prevAlign );
		return FF_SUCCESS;
	}
	catch( ... ) { Log( "exception di ProcessOpenGL" ); return FF_FAIL; }
}

FFResult ScreenCapture::DeInitGL()
{
	try
	{
		Log( "DeInitGL" );
		glReady = false;
		if( svc ) { CaptureService::Release(); svc = nullptr; }
		shader.FreeGLResources();
		quad.Release();
		if( tex ) { glDeleteTextures( 1, &tex ); tex = 0; }
		texW = texH = 0;
		serial = 0;
		return FF_SUCCESS;
	}
	catch( ... ) { Log( "exception di DeInitGL" ); return FF_FAIL; }
}

FFResult ScreenCapture::SetFloatParameter( unsigned int i, float v )
{
	switch( i )
	{
	case 0: pMonitor = v; break;
	case 1: pX = v; break;
	case 2: pY = v; break;
	case 3: pW = v; break;
	case 4: pH = v; break;
	default: return FF_FAIL;
	}
	return FF_SUCCESS;
}

float ScreenCapture::GetFloatParameter( unsigned int i )
{
	switch( i )
	{
	case 0: return pMonitor;
	case 1: return pX;
	case 2: return pY;
	case 3: return pW;
	case 4: return pH;
	}
	return 0.0f;
}
