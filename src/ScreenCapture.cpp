#include "ScreenCapture.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <string>
#include <cwctype>
#include <cstring>
#include <dwmapi.h>

using namespace ffglex;
using Microsoft::WRL::ComPtr;

static CFFGLPluginInfo PluginInfo(
	PluginFactory<ScreenCapture>,
	"PJSC",
	"PJP Screen Capture",
	2, 1,
	1, 0,
	FF_SOURCE,
	"Live capture monitor atau window aplikasi",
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

// ---------------------------------------------------------------------------------------------
// Helper window
// ---------------------------------------------------------------------------------------------
#ifndef PW_CLIENTONLY
#define PW_CLIENTONLY 0x1
#endif
#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x2
#endif

static std::wstring Widen( const std::string& s )
{
	if( s.empty() ) return std::wstring();
	const int n = MultiByteToWideChar( CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0 );
	std::wstring w( (size_t)std::max( n, 0 ), L'\0' );
	if( n > 0 ) MultiByteToWideChar( CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n );
	return w;
}

static std::string Narrow( const std::wstring& w )
{
	if( w.empty() ) return std::string();
	const int n = WideCharToMultiByte( CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr );
	std::string s( (size_t)std::max( n, 0 ), '\0' );
	if( n > 0 ) WideCharToMultiByte( CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr );
	return s;
}

static bool ContainsNoCase( const std::wstring& hay, const std::wstring& needle )
{
	if( needle.empty() ) return true;
	auto it = std::search( hay.begin(), hay.end(), needle.begin(), needle.end(),
	                       []( wchar_t a, wchar_t b ) { return std::towlower( a ) == std::towlower( b ); } );
	return it != hay.end();
}

static std::wstring WindowTitle( HWND h )
{
	wchar_t buf[512] = {};
	const int n = GetWindowTextW( h, buf, 512 );
	return std::wstring( buf, (size_t)std::max( n, 0 ) );
}

// window "normal" yang terlihat di taskbar / Alt+Tab
static bool IsCapturable( HWND h )
{
	if( !IsWindowVisible( h ) ) return false;
	if( GetWindow( h, GW_OWNER ) != nullptr ) return false;
	if( GetWindowLongPtrW( h, GWL_EXSTYLE ) & WS_EX_TOOLWINDOW ) return false;
	BOOL cloaked = FALSE;
	DwmGetWindowAttribute( h, DWMWA_CLOAKED, &cloaked, sizeof( cloaked ) );
	if( cloaked ) return false;
	RECT rc = {};
	if( !GetClientRect( h, &rc ) || rc.right < 2 || rc.bottom < 2 ) return false; // minimize / kosong
	return true;
}

struct EnumData
{
	std::vector<std::pair<HWND, std::wstring>> found;
	std::wstring needle; // kosong = ambil semua
	bool firstOnly = false;
};

static BOOL CALLBACK EnumWindowsProc( HWND h, LPARAM lp )
{
	EnumData* d = reinterpret_cast<EnumData*>( lp );
	if( !IsCapturable( h ) ) return TRUE;
	const std::wstring t = WindowTitle( h );
	if( t.empty() || t == L"Program Manager" ) return TRUE;
	if( !ContainsNoCase( t, d->needle ) ) return TRUE;
	d->found.push_back( { h, t } );
	return d->firstOnly ? FALSE : TRUE;
}

static HWND FindWindowByTitle( const std::wstring& needle )
{
	EnumData d;
	d.needle    = needle;
	d.firstOnly = true;
	EnumWindows( EnumWindowsProc, reinterpret_cast<LPARAM>( &d ) );
	return d.found.empty() ? nullptr : d.found[0].first;
}

// ---------------------------------------------------------------------------------------------
// Label dropdown
// ---------------------------------------------------------------------------------------------
// "Monitor 1 - 1920x1080 (utama)"
static std::string MonitorLabel( int i, const std::vector<OutputTarget>& list )
{
	std::string s = "Monitor " + std::to_string( i + 1 );
	if( i >= (int)list.size() ) return s;
	DXGI_OUTPUT_DESC d = {};
	if( FAILED( list[i].output->GetDesc( &d ) ) ) return s;
	const int w = d.DesktopCoordinates.right - d.DesktopCoordinates.left;
	const int h = d.DesktopCoordinates.bottom - d.DesktopCoordinates.top;
	s += " - " + std::to_string( w ) + "x" + std::to_string( h );
	if( d.DesktopCoordinates.left == 0 && d.DesktopCoordinates.top == 0 ) s += " (utama)";
	return s;
}

ScreenCapture::ScreenCapture()
{
	SetMinInputs( 0 );
	SetMaxInputs( 0 );

	// Daftar sumber: semua monitor + semua window yang sedang terbuka (maks 64 pilihan)
	const auto outs = ListOutputs();
	monitorCount    = std::max( 1, (int)std::min<size_t>( outs.size(), 8 ) );

	EnumData ed;
	EnumWindows( EnumWindowsProc, reinterpret_cast<LPARAM>( &ed ) );
	const size_t maxWin = (size_t)( 64 - monitorCount );
	for( size_t i = 0; i < ed.found.size() && windows.size() < maxWin; i++ )
		windows.push_back( { ed.found[i].first, ed.found[i].second } );

	const unsigned int total = (unsigned int)monitorCount + (unsigned int)windows.size();
	SetOptionParamInfo( 0, "Sumber", total, 0.0f );
	for( int i = 0; i < monitorCount; i++ )
		SetParamElementInfo( 0, i, MonitorLabel( i, outs ).c_str(), (float)i );
	for( size_t k = 0; k < windows.size(); k++ )
	{
		std::wstring t = windows[k].title;
		if( t.size() > 48 ) t = t.substr( 0, 48 ) + L"...";
		const std::string label = "Window: " + Narrow( t );
		SetParamElementInfo( 0, (unsigned int)monitorCount + (unsigned int)k, label.c_str(), (float)( monitorCount + (int)k ) );
	}

	SetParamInfof( 1, "X",      FF_TYPE_STANDARD );
	SetParamInfof( 2, "Y",      FF_TYPE_STANDARD );
	SetParamInfof( 3, "Lebar",  FF_TYPE_STANDARD );
	SetParamInfof( 4, "Tinggi", FF_TYPE_STANDARD );
	SetParamInfo( 5, "Cari Judul Window", FF_TYPE_TEXT, (const char*)"" );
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

void ScreenCapture::PushFrame( const uint8_t* src, int w, int h, size_t pitch )
{
	std::lock_guard<std::mutex> lock( mtx );
	frame.resize( (size_t)w * h * 4 );
	for( int y = 0; y < h; y++ )
		memcpy( &frame[(size_t)y * w * 4], src + (size_t)y * pitch, (size_t)w * 4 );
	frameW   = w;
	frameH   = h;
	frameNew = true;
}

void ScreenCapture::CaptureLoop()
{
	while( running )
	{
		const int gen    = configGen;
		const int source = sourceIdx;
		std::string filter;
		{
			std::lock_guard<std::mutex> lock( textMtx );
			filter = titleFilter;
		}
		if( filter.empty() && source < monitorCount )
			CaptureMonitor( source, gen );
		else
			CaptureWindow( source, filter, gen );
	}
}

// --- Capture monitor penuh (DXGI Desktop Duplication) ---------------------------------------
void ScreenCapture::CaptureMonitor( int monitor, int gen )
{
	while( running && gen == configGen )
	{
		auto list = ListOutputs();
		if( list.empty() ) { Sleep( 500 ); continue; }
		const int idx = std::min( monitor, (int)list.size() - 1 );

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

		while( running && gen == configGen )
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
				sd.Usage          = D3D11_USAGE_STAGING;
				sd.BindFlags      = 0;
				sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				sd.MiscFlags      = 0;
				staging.Reset();
				if( FAILED( dev->CreateTexture2D( &sd, nullptr, &staging ) ) ) { dupl->ReleaseFrame(); break; }
				stW = d.Width;
				stH = d.Height;
			}

			ctx->CopyResource( staging.Get(), src.Get() );
			dupl->ReleaseFrame();

			D3D11_MAPPED_SUBRESOURCE m;
			if( SUCCEEDED( ctx->Map( staging.Get(), 0, D3D11_MAP_READ, 0, &m ) ) )
			{
				PushFrame( (const uint8_t*)m.pData, (int)stW, (int)stH, (size_t)m.RowPitch );
				ctx->Unmap( staging.Get(), 0 );
			}
		}
	}
}

// --- Capture satu window aplikasi (PrintWindow, tetap jalan walau tertutup window lain) ---------
HWND ScreenCapture::ResolveWindow( int source, const std::wstring& filter ) const
{
	if( !filter.empty() ) return FindWindowByTitle( filter ); // pencarian teks menang atas dropdown

	const int k = source - monitorCount;
	if( k < 0 || k >= (int)windows.size() ) return nullptr;
	const WindowEntry& e = windows[(size_t)k];
	if( IsWindow( e.hwnd ) ) return e.hwnd;
	return FindWindowByTitle( e.title ); // window ditutup lalu dibuka lagi -> cari berdasarkan judul
}

void ScreenCapture::CaptureWindow( int source, const std::string& filter, int gen )
{
	SetThreadDpiAwarenessContext( DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 );

	const std::wstring wfilter = Widen( filter );
	HWND target                = nullptr;

	HDC screenDC   = GetDC( nullptr );
	HDC memDC      = CreateCompatibleDC( screenDC );
	HBITMAP bmp    = nullptr;
	HGDIOBJ oldBmp = nullptr;
	void* bits     = nullptr;
	int bw = 0, bh = 0;

	while( running && gen == configGen )
	{
		const DWORD t0 = GetTickCount();

		if( !target || !IsWindow( target ) )
		{
			target = ResolveWindow( source, wfilter );
			if( !target ) { Sleep( 250 ); continue; } // window belum ada / belum dibuka
		}
		if( IsIconic( target ) ) { Sleep( 100 ); continue; } // diminimize: tahan frame terakhir

		RECT rc = {};
		GetClientRect( target, &rc );
		const int w = rc.right, h = rc.bottom;
		if( w < 2 || h < 2 || w > 8192 || h > 8192 ) { Sleep( 100 ); continue; }

		if( !bmp || w != bw || h != bh )
		{
			if( bmp )
			{
				SelectObject( memDC, oldBmp );
				DeleteObject( bmp );
				bmp = nullptr;
			}
			BITMAPINFO bi                 = {};
			bi.bmiHeader.biSize           = sizeof( BITMAPINFOHEADER );
			bi.bmiHeader.biWidth          = w;
			bi.bmiHeader.biHeight         = -h; // top-down
			bi.bmiHeader.biPlanes         = 1;
			bi.bmiHeader.biBitCount       = 32;
			bi.bmiHeader.biCompression    = BI_RGB;
			bmp = CreateDIBSection( screenDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0 );
			if( !bmp ) { bw = bh = 0; Sleep( 100 ); continue; }
			HGDIOBJ prev = SelectObject( memDC, bmp );
			if( !oldBmp ) oldBmp = prev;
			bw = w;
			bh = h;
		}

		if( PrintWindow( target, memDC, PW_CLIENTONLY | PW_RENDERFULLCONTENT ) )
			PushFrame( (const uint8_t*)bits, w, h, (size_t)w * 4 );
		else
			Sleep( 50 );

		// target ~30 fps
		const DWORD used = GetTickCount() - t0;
		if( used < 33 ) Sleep( 33 - used );
	}

	if( bmp )
	{
		SelectObject( memDC, oldBmp );
		DeleteObject( bmp );
	}
	DeleteDC( memDC );
	ReleaseDC( nullptr, screenDC );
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
	case 0:
	{
		pSource         = v;
		const int total = monitorCount + (int)windows.size();
		sourceIdx       = std::max( 0, std::min( total - 1, (int)( v + 0.5f ) ) ); // nilai = nomor pilihan dropdown
		configGen++;
		break;
	}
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
	case 0: return pSource;
	case 1: return pX;
	case 2: return pY;
	case 3: return pW;
	case 4: return pH;
	}
	return 0.0f;
}

FFResult ScreenCapture::SetTextParameter( unsigned int i, const char* v )
{
	if( i != 5 ) return FF_FAIL;
	titleHost = v ? v : "";
	{
		std::lock_guard<std::mutex> lock( textMtx );
		titleFilter = titleHost;
	}
	configGen++;
	return FF_SUCCESS;
}

char* ScreenCapture::GetTextParameter( unsigned int i )
{
	if( i != 5 ) return nullptr;
	return const_cast<char*>( titleHost.c_str() );
}
