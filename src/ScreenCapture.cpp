#include "ScreenCapture.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>

using namespace ffglex;
using Microsoft::WRL::ComPtr;

static CFFGLPluginInfo PluginInfo(
	PluginFactory<ScreenCapture>,
	"PJSC",
	"PJP Screen Capture",
	2, 1,
	1, 0,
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
	// baris 0 tekstur = bagian atas layar
	vec2 t = vec2( cropPos.x + uv.x * cropSize.x,
	               cropPos.y + ( 1.0 - uv.y ) * cropSize.y );
	fragColor = vec4( texture( inputTexture, t ).rgb, 1.0 ); // data BGRA diupload sebagai GL_BGRA
}
)";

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

ScreenCapture::ScreenCapture()
{
	SetMinInputs( 0 );
	SetMaxInputs( 0 );
	SetParamInfof( 0, "Monitor", FF_TYPE_STANDARD ); // 0=Mon1, 0.25=Mon2, 0.5=Mon3, 0.75=Mon4
	SetParamInfof( 1, "X",       FF_TYPE_STANDARD );
	SetParamInfof( 2, "Y",       FF_TYPE_STANDARD );
	SetParamInfof( 3, "Lebar",   FF_TYPE_STANDARD );
	SetParamInfof( 4, "Tinggi",  FF_TYPE_STANDARD );
}

ScreenCapture::~ScreenCapture() { StopWorker(); }

void ScreenCapture::StartWorker()
{
	if( running ) return;
	running = true;
	worker = std::thread( &ScreenCapture::CaptureLoop, this );
}

void ScreenCapture::StopWorker()
{
	running = false;
	if( worker.joinable() ) worker.join();
}

void ScreenCapture::CaptureLoop()
{
	while( running )
	{
		const int want = monitorIdx;
		auto list = ListOutputs();
		if( list.empty() ) { Sleep( 500 ); continue; }
		const int idx = std::min( want, (int)list.size() - 1 );

		ComPtr<ID3D11Device> dev;
		ComPtr<ID3D11DeviceContext> ctx;
		if( FAILED( D3D11CreateDevice( list[idx].adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
		                               nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx ) ) )
		{ Sleep( 500 ); continue; }

		ComPtr<IDXGIOutput1> out1;
		if( FAILED( list[idx].output.As( &out1 ) ) ) { Sleep( 500 ); continue; }

		ComPtr<IDXGIOutputDuplication> dupl;
		if( FAILED( out1->DuplicateOutput( dev.Get(), &dupl ) ) ) { Sleep( 500 ); continue; }

		ComPtr<ID3D11Texture2D> staging;
		UINT stW = 0, stH = 0;

		while( running && want == monitorIdx )
		{
			DXGI_OUTDUPL_FRAME_INFO info = {};
			ComPtr<IDXGIResource> res;
			HRESULT hr = dupl->AcquireNextFrame( 50, &info, &res );
			if( hr == DXGI_ERROR_WAIT_TIMEOUT ) continue;
			if( FAILED( hr ) ) break; // access lost (ganti resolusi, UAC, dll) -> buat ulang

			if( info.LastPresentTime.QuadPart == 0 ) { dupl->ReleaseFrame(); continue; } // hanya update kursor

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
				stW = d.Width; stH = d.Height;
			}

			ctx->CopyResource( staging.Get(), src.Get() );
			dupl->ReleaseFrame();

			D3D11_MAPPED_SUBRESOURCE m;
			if( SUCCEEDED( ctx->Map( staging.Get(), 0, D3D11_MAP_READ, 0, &m ) ) )
			{
				{
					std::lock_guard<std::mutex> lock( mtx );
					frame.resize( (size_t)stW * stH * 4 );
					for( UINT y = 0; y < stH; y++ )
						memcpy( &frame[(size_t)y * stW * 4], (uint8_t*)m.pData + (size_t)y * m.RowPitch, (size_t)stW * 4 );
					frameW = (int)stW;
					frameH = (int)stH;
					frameNew = true;
				}
				ctx->Unmap( staging.Get(), 0 );
			}
		}
	}
}

FFResult ScreenCapture::InitGL( const FFGLViewportStruct* vp )
{
	if( !shader.Compile( vertexShader, fragShader ) ) return FF_FAIL;
	if( !quad.Initialise() ) return FF_FAIL;
	glGenTextures( 1, &tex );
	StartWorker();
	return CFFGLPlugin::InitGL( vp );
}

FFResult ScreenCapture::ProcessOpenGL( ProcessOpenGLStruct* )
{
	{
		std::lock_guard<std::mutex> lock( mtx );
		if( frameNew && frameW > 0 )
		{
			glBindTexture( GL_TEXTURE_2D, tex );
			glPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
			if( frameW != texW || frameH != texH )
			{
				texW = frameW; texH = frameH;
				glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, texW, texH, 0, GL_BGRA, GL_UNSIGNED_BYTE, frame.data() );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
				glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
			}
			else
			{
				glTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, texW, texH, GL_BGRA, GL_UNSIGNED_BYTE, frame.data() );
			}
			glBindTexture( GL_TEXTURE_2D, 0 );
			frameNew = false;
		}
	}
	if( texW == 0 ) return FF_SUCCESS;

	ScopedShaderBinding shaderBinding( shader.GetGLID() );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, tex );
	shader.Set( "inputTexture", 0 );
	shader.Set( "cropPos", pX, pY );
	shader.Set( "cropSize", std::max( 0.02f, pW ), std::max( 0.02f, pH ) );
	quad.Draw();
	glBindTexture( GL_TEXTURE_2D, 0 );
	return FF_SUCCESS;
}

FFResult ScreenCapture::DeInitGL()
{
	StopWorker();
	shader.FreeGLResources();
	quad.Release();
	if( tex ) { glDeleteTextures( 1, &tex ); tex = 0; }
	texW = texH = 0;
	return FF_SUCCESS;
}

FFResult ScreenCapture::SetFloatParameter( unsigned int i, float v )
{
	switch( i )
	{
	case 0: pMonitor = v; monitorIdx = std::max( 0, std::min( 3, (int)( v * 4.0f + 0.5f ) ) ); // dibulatkan agar slider tidak "meleset" break;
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
