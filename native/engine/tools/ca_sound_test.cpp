// ca_sound_test - the engine's sound system (CSoundMgr, sound/src) on the native sound backend
// (native/sound: Miles API on a software mixer + CoreAudio), with real game sounds.
//
// Boots the engine like ca_engine_headless (ClientMgr::Init up to the client shell, all resource
// trees of client.cpp), initializes sound through ILTClientSoundMgr::InitSound and plays, on a
// timeline:
//   A  0.0 s  2D   UI_SND\DRAW.WAV (22.05 kHz mono)          engine PlaySound (local)
//   B  2.0 s  3D   SND\BRUSH_WOOD\WATERLOOP_1S.WAV, looping,  engine PlaySound (PLAYSOUND_3D), moved
//                  once around the listener (right, front, left, behind, right) in 4 s with
//                  SetSoundPosition, then KillSound
//   C  6.2 s  BGM  Game\BGM\Map_Loading.mp3 streamed           engine PlayBackgroundStream
//   D  after C: backend features the engine does not use, on a synthesized 1 kHz sine WAV through
//              the Miles API directly: playback rate x2 (pitch), hard-left pan, loop block x3.
//   E  after D: PCM push streams (ltmac_pcm_*, the sound path of Bink movies, WP-MEDIA): a 1 kHz
//              sine pushed at 48 kHz stereo (resampled), then 22.05 kHz mono at gain 0.5 (Bink
//              volume 16384); level (RMS +-0.5 dB), frequency, length and the played-frame clock.
//
//   --offline  no audio device: the timeline is rendered with ltmac_sound_render() into a WAV
//              (--wav PATH), which is then read back and analysed: exact length, A's duration
//              matches the file, B's left/right balance follows the source around the listener,
//              C is non-silent for the stream's duration and silent after it, D's durations,
//              frequency and channel separation.
//   --live     (default) the same timeline in real time on the default output device; checks
//              that the device ran, the mixer kept up and each phase produced sound.
//
// usage: ca_sound_test [--offline|--live] [--wav PATH] [--game DIR] [--quiet]
#include "bdefs.h"

#include "clientmgr.h"
#include "client_filemgr.h"
#include "soundmgr.h"
#include "model_manager.h"
#include "icommandlineargs.h"
#include "CA_LocaleLanguageCode.h"
#include "sys/mac/client_mac.h"
#include "../../sound/include/ltmac_sound.h"

#include <math.h>
#include <algorithm>
#include <string>
#include <vector>

static ICommandLineArgs *command_line_args;
define_holder(ICommandLineArgs, command_line_args);

static IClientFileMgr *client_file_mgr;
define_holder(IClientFileMgr, client_file_mgr);

extern HDIGDRIVER g_hMssDigDriver;   // sound/src/soundmgr.cpp

static int g_nFailures = 0;

static void Check(const char *pName, bool bOk, const char *pFmt = "", ...)
{
	char detail[768];
	va_list ap;
	va_start(ap, pFmt);
	vsnprintf(detail, sizeof(detail), pFmt, ap);
	va_end(ap);
	printf("CHECK %-12s %s %s\n", pName, bOk ? "OK  " : "FAIL", detail);
	fflush(stdout);
	if (!bOk)
		++g_nFailures;
}

static const char *g_GameRezFiles[] = {
	"GMS", "ATTACH_M", "ATTACH_T", "CHARS_M_BODY", "CHARS_M_FACE", "CHARS_M_HAND", "CHARS_M_HEAD",
	"CHARS_T_FACE", "CHARS_T_HAND", "CHARS_T_HEAD", "ClanMark0", "CLASSICONS", "CLIENTFX", "FONTS", "FX",
	"GUNS_M_HH", "GUNS_M_PV_OPTION", "GUNS_PT", "GUNS_SC", "GUNS_SND_AR", "GUNS_SND_ETC", "GUNS_SND_IMPACTS",
	"GUNS_SND_LAUNCHER", "GUNS_SND_MELEE", "GUNS_SND_MG", "GUNS_SND_OPTION", "GUNS_SND_Pistol", "GUNS_SND_SG",
	"GUNS_SND_SHELLS", "GUNS_SND_SMG", "GUNS_SND_SR", "GUNS_SND_Throwing", "GUNS_T_HH", "GUNS_T_PV_AR",
	"GUNS_T_PV_ETC", "GUNS_T_PV_HAND", "GUNS_T_PV_LAUNCHER", "GUNS_T_PV_MELEE", "GUNS_T_PV_MG",
	"GUNS_T_PV_OPTION", "GUNS_T_PV_Pistol", "GUNS_T_PV_SG", "GUNS_T_PV_SMG", "GUNS_T_PV_SR",
	"GUNS_T_PV_Throwing", "LOGO", "MODELS", "PREFABS", "PROPS", "PS", "SND", "TEXFX", "UI_SCR_Clan",
	"UI_SCR_Common", "UI_SCR_Create", "UI_SCR_Gameroom", "UI_SCR_Inventory", "UI_SCR_ItemImage",
	"UI_SCR_Loading", "UI_SCR_Lobby", "UI_SCR_Messenger", "UI_SCR_Modification", "UI_SCR_Popup",
	"UI_SCR_Result", "UI_SCR_ServerList", "UI_SCR_Shop", "UI_SND", "WORLDS", "UI_HUD_Weapon",
	"UI_HUD_ScoreBoard", "UI_HUD_RadarMap", "UI_HUD_Message", "UI_HUD_Map", "UI_HUD_KillCam",
	"UI_HUD_Indicator", "UI_HUD_Common", "UI_HUD_Character", "GUNSMITH_NPC", "UI_SCR_Gunsmith", "Sprites",
	"GMS", "GUNS_M_PV_OPTION", "TEXTURESCRIPTS", "TEXTUREEFFECTGROUPS", "WORLDS2", "WORLDS3",
	"CHARS_SND", "ATTRIBUTES", "CHARS_T_BODY", "GUNS_M_PV_AR", "GUNS_M_PV_ETC", "GUNS_M_PV_LAUNCHER",
	"GUNS_M_PV_MELEE", "GUNS_M_PV_MG", "GUNS_M_PV_Pistol", "GUNS_M_PV_SG", "GUNS_M_PV_SMG", "GUNS_M_PV_SR",
	"GUNS_M_PV_Throwing", "RS", "SHADERS", "TEXTURES", "XML",
};

static const char *k2DSound = "UI_SND\\DRAW.WAV";
static const char *k3DSound = "SND\\BRUSH_WOOD\\WATERLOOP_1S.WAV";
static const char *kStream = "Game\\BGM\\Map_Loading.mp3";
static const float k3DRadius = 200.0f;
static const float kSilence = 0.002f;     // |x| above this counts as sound (about -54 dBFS)

// ---- small WAV helpers -----------------------------------------------------------------------------
static void Put16(std::vector<uint8> &v, uint16 x) { v.push_back((uint8)x); v.push_back((uint8)(x >> 8)); }
static void Put32(std::vector<uint8> &v, uint32 x) { Put16(v, (uint16)x); Put16(v, (uint16)(x >> 16)); }

static std::vector<uint8> MakeWav(int rate, int channels, const std::vector<int16> &pcm)
{
	std::vector<uint8> v;
	uint32 dataBytes = (uint32)pcm.size() * 2;
	v.insert(v.end(), { 'R', 'I', 'F', 'F' });
	Put32(v, 36 + dataBytes);
	v.insert(v.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
	Put32(v, 16);
	Put16(v, 1);
	Put16(v, (uint16)channels);
	Put32(v, (uint32)rate);
	Put32(v, (uint32)(rate * channels * 2));
	Put16(v, (uint16)(channels * 2));
	Put16(v, 16);
	v.insert(v.end(), { 'd', 'a', 't', 'a' });
	Put32(v, dataBytes);
	for (int16 s : pcm)
		Put16(v, (uint16)s);
	return v;
}

static bool WriteWavFile(const char *path, const std::vector<float> &stereo)
{
	std::vector<int16> pcm(stereo.size());
	for (size_t i = 0; i < stereo.size(); ++i)
	{
		float x = stereo[i] * 32767.0f;
		pcm[i] = (int16)(x > 32767.0f ? 32767 : (x < -32768.0f ? -32768 : lrintf(x)));
	}
	std::vector<uint8> v = MakeWav(LTMAC_SOUND_RATE, 2, pcm);
	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	bool ok = fwrite(v.data(), 1, v.size(), f) == v.size();
	fclose(f);
	return ok;
}

// Reads a 16-bit PCM WAV (the one we wrote) back as float frames.
static bool ReadWavFile(const char *path, std::vector<float> &out, int &rate, int &channels)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	std::vector<uint8> v;
	uint8 buf[65536];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		v.insert(v.end(), buf, buf + n);
	fclose(f);
	if (v.size() < 44 || memcmp(&v[0], "RIFF", 4) || memcmp(&v[8], "WAVE", 4))
		return false;
	size_t off = 12;
	int bits = 0;
	while (off + 8 <= v.size())
	{
		uint32 len;
		memcpy(&len, &v[off + 4], 4);
		if (!memcmp(&v[off], "fmt ", 4))
		{
			channels = v[off + 10] | v[off + 11] << 8;
			memcpy(&rate, &v[off + 12], 4);
			bits = v[off + 22] | v[off + 23] << 8;
		}
		else if (!memcmp(&v[off], "data", 4) && bits == 16)
		{
			size_t count = std::min<size_t>(len, v.size() - off - 8) / 2;
			out.resize(count);
			for (size_t i = 0; i < count; ++i)
			{
				int16 s;
				memcpy(&s, &v[off + 8 + 2 * i], 2);
				out[i] = s / 32768.0f;
			}
			return true;
		}
		off += 8 + len + (len & 1);
	}
	return false;
}

// Last time (seconds from 0) at which a 16-bit mono/stereo PCM game sound exceeds the threshold.
// Miles 9's stereo 3D levels for a source in direction (x, z) of the listener (face +Z, up +Y):
// the two speakers at +-45 degrees plus the virtual rear speaker, constant-power pan over the
// reception angles with falloff power 3 (wavefile.cpp SS_calculate_3D_channel_levels), written out
// here independently of native/sound's port.
static void MilesStereoLevels(double x, double z, double &l, double &r)
{
	const double PI = 3.14159265, R = 0.707106781;
	const double dir[3][2] = { { -R, R }, { R, R }, { 0.0, -1.0 } };   // left, right, virtual (x, z)
	double n = sqrt(x * x + z * z);
	x /= n;
	z /= n;
	double a[3], sum = 0;
	for (int i = 0; i < 3; ++i)
	{
		double c = dir[i][0] * x + dir[i][1] * z;
		a[i] = c > 0.9999 ? PI : (c < -0.9999 ? 0.0 : PI - acos(c));
		sum += a[i];
	}
	double v = sqrt(pow(a[2], 3.0) / sum) / 6.0;   // the virtual speaker's share for each side
	l = std::min(1.0, (sqrt(pow(a[0], 3.0) / sum) + v) / sqrt(3.0));
	r = std::min(1.0, (sqrt(pow(a[1], 3.0) / sum) + v) / sqrt(3.0));
}

static double SourceAudibleEnd(const char *pName, double &duration)
{
	duration = 0.0;
	FileRef ref;
	ref.m_FileType = FILE_ANYFILE;
	ref.m_pFilename = pName;
	ILTStream *pStream = client_file_mgr->OpenFile(&ref);
	if (!pStream)
		return -1.0;
	uint32 len = 0;
	pStream->GetLen(&len);
	std::vector<uint8> v(len);
	pStream->Read(v.data(), len);
	pStream->Release();
	int ch = 0, rate = 0, bits = 0;
	for (size_t off = 12; off + 8 <= v.size();)
	{
		uint32 clen;
		memcpy(&clen, &v[off + 4], 4);
		if (!memcmp(&v[off], "fmt ", 4))
		{
			ch = v[off + 10];
			memcpy(&rate, &v[off + 12], 4);
			bits = v[off + 22];
		}
		else if (!memcmp(&v[off], "data", 4) && bits == 16 && ch > 0 && rate > 0)
		{
			size_t frames = std::min<size_t>(clen, v.size() - off - 8) / (2 * ch);
			duration = (double)frames / rate;
			size_t last = 0;
			for (size_t i = 0; i < frames * ch; ++i)
			{
				int16 s;
				memcpy(&s, &v[off + 8 + 2 * i], 2);
				if (fabsf(s / 32768.0f) > kSilence)
					last = i / ch;
			}
			return (double)last / rate;
		}
		off += 8 + clen + (clen & 1);
	}
	return -1.0;
}

// ---- analysis of the rendered output ---------------------------------------------------------------
struct Span
{
	const std::vector<float> &x;
	size_t a, b;   // frames [a, b)
	Span(const std::vector<float> &x_, double t0, double t1) : x(x_)
	{
		size_t n = x.size() / 2;
		a = std::min<size_t>(n, (size_t)lround(t0 * LTMAC_SOUND_RATE));
		b = std::min<size_t>(n, (size_t)lround(t1 * LTMAC_SOUND_RATE));
	}
	double rms(int c) const
	{
		double s = 0;
		for (size_t i = a; i < b; ++i)
			s += (double)x[2 * i + c] * x[2 * i + c];
		return b > a ? sqrt(s / (b - a)) : 0.0;
	}
	float peak(int c) const
	{
		float p = 0;
		for (size_t i = a; i < b; ++i)
			p = std::max(p, fabsf(x[2 * i + c]));
		return p;
	}
	// first/last frame above the threshold on either channel, in seconds (or -1)
	double first(float thr = kSilence) const
	{
		for (size_t i = a; i < b; ++i)
			if (fabsf(x[2 * i]) > thr || fabsf(x[2 * i + 1]) > thr)
				return (double)i / LTMAC_SOUND_RATE;
		return -1;
	}
	double last(float thr = kSilence) const
	{
		for (size_t i = b; i > a; --i)
			if (fabsf(x[2 * (i - 1)]) > thr || fabsf(x[2 * (i - 1) + 1]) > thr)
				return (double)(i - 1) / LTMAC_SOUND_RATE;
		return -1;
	}
	// dominant frequency of the left channel from rising zero crossings
	double frequency() const
	{
		int n = 0;
		double t0 = -1, t1 = -1;
		for (size_t i = a + 1; i < b; ++i)
			if (x[2 * (i - 1)] < 0.0f && x[2 * i] >= 0.0f)
			{
				double t = (double)i / LTMAC_SOUND_RATE;
				if (t0 < 0) t0 = t;
				t1 = t;
				++n;
			}
		return n > 1 ? (n - 1) / (t1 - t0) : 0.0;
	}
};

// ---- timeline ----------------------------------------------------------------------------------------
struct Timeline
{
	double tA = 0.0, tB = 2.0, tBEnd = 6.0, tC = 6.2;
	double streamDur = 0.0;          // from AIL_stream_ms_position
	double tD = 0.0;                 // backend phase start
	double tD1, tD2, tD3, tE1, tE2, tEnd;
	void finish(double streamSeconds)
	{
		streamDur = streamSeconds;
		tD = tC + streamDur + 0.6;
		tD1 = tD;
		tD2 = tD + 0.6;
		tD3 = tD + 1.3;
		tE1 = tD + 2.4;
		tE2 = tE1 + 0.7;
		tEnd = tE2 + 0.8;
	}
};

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);

	std::string gameRoot = "../MacPort/Client";
	if (const char *pEnv = getenv("CA_GAME_ROOT"))
		gameRoot = pEnv;
	bool bOffline = false, bQuiet = true;
	std::string wavPath;
	std::vector<char *> engineArgs;
	engineArgs.push_back(argv[0]);
	for (int i = 1; i < argc; ++i)
	{
		std::string a = argv[i];
		if (a == "--offline") bOffline = true;
		else if (a == "--live") bOffline = false;
		else if (a == "--wav" && i + 1 < argc) wavPath = argv[++i];
		else if (a == "--game" && i + 1 < argc) gameRoot = argv[++i];
		else if (a == "--verbose") bQuiet = false;
		else engineArgs.push_back(argv[i]);
	}
	if (bOffline && wavPath.empty())
	{
		char cwd[1024];
		wavPath = std::string(getcwd(cwd, sizeof(cwd)) ? cwd : ".") + "/sound-test.wav";
	}
	if (chdir(gameRoot.c_str()) != 0)
	{
		fprintf(stderr, "ca_sound_test: can't enter game root %s\n", gameRoot.c_str());
		return 100;
	}
	printf("ca_sound_test: game root %s, %s mode\n", gameRoot.c_str(), bOffline ? "offline" : "live");
	dsi_SetConsoleEcho(!bQuiet);

	// ---- engine start (as ca_engine_headless) -------------------------------------------------------
	command_line_args->Init((int32)engineArgs.size(), &engineArgs[0]);
	CA_LanguageLocale::Init();
	g_IsHeadlessClient = true;
	g_ClientGlob = ClientGlob();
	g_ClientGlob.m_bConsoleEnabled = true;
	g_ClientGlob.m_bInputEnabled = LTTRUE;
	g_ClientGlob.m_WndClassName = (char *)"Combat_Arms";
	g_ClientGlob.m_WndCaption = "Combat_Arms";
	if (dsi_Init() != 0)
	{
		Check("dsi_Init", false);
		return 1;
	}
	ModelManager::Init();
	cm_Init();
	g_ClientGlob.m_bClientActive = LTTRUE;
	std::vector<std::string> trees;
	trees.push_back("Game");
	for (size_t i = 0; i < sizeof(g_GameRezFiles) / sizeof(g_GameRezFiles[0]); ++i)
		trees.push_back(std::string("Game\\") + g_GameRezFiles[i] + ".rez");
	trees.push_back("engine.rez");
	const char *resTrees[MAX_RESTREES];
	uint32 nResTrees = 0;
	for (size_t i = 0; i < trees.size() && nResTrees < MAX_RESTREES; ++i)
		resTrees[nResTrees++] = trees[i].c_str();
	const char *configFiles[] = { "autoexec.cfg" };
	g_bMacSkipClientShell = true;
	LTRESULT r = g_pClientMgr ? g_pClientMgr->Init(resTrees, nResTrees, 1, configFiles) : LT_ERROR;
	Check("engine", ERROR_CODE(r) == LT_MISSINGSHELLDLL, "ClientMgr::Init up to the client shell (%u resource trees)",
		(unsigned)nResTrees);
	if (ERROR_CODE(r) != LT_MISSINGSHELLDLL)
		_exit(1);

	// ---- sound init (what CShell does through ILTClientSoundMgr::InitSound) --------------------------
	if (bOffline)
		ltmac_sound_set_offline(1);
	CSoundMgr *pSM = GetClientILTSoundMgrImpl();
	InitSoundInfo info;
	info.Init();
	info.m_nNumSWVoices = 64;
	info.m_nSampleRate = 44100;
	info.m_nVolume = 100;
	r = pSM ? pSM->InitSound(&info) : LT_ERROR;
	LTMacSoundStats st;
	ltmac_sound_get_stats(&st);
	Check("init", r == LT_OK && pSM->IsValid() && g_hMssDigDriver != NULL && st.drivers_open == 2,
		"InitSound %u, %d drivers (sound + BGM), %d sample handles allocated by CSoundMgr, %s",
		(unsigned)r, st.drivers_open, st.samples_allocated,
		bOffline ? "offline" : (st.device_open ? st.device_name : "NO DEVICE"));
	if (!g_hMssDigDriver)
		_exit(1);
	if (!bOffline)
		printf("  output device: \"%s\" at %.0f Hz (mixer %d Hz stereo float)\n", st.device_name, st.device_rate,
			LTMAC_SOUND_RATE);

	// stream duration (as CBGMManager::IsPlayable opens the file)
	Timeline tl;
	{
		HSTREAM h = AIL_open_stream(g_hMssDigDriver, kStream, 0);
		S32 total = 0, cur = 0;
		if (h)
		{
			AIL_stream_ms_position(h, &total, &cur);
			AIL_close_stream(h);
		}
		Check("stream-open", h != NULL && total > 500, "%s: %d ms (AIL_open_stream/AIL_stream_ms_position)", kStream,
			(int)total);
		tl.finish(total / 1000.0);
	}

	// synthesized test tone for phase D: 0.5 s 1 kHz sine, 22050 Hz mono 16-bit, amplitude 0.5
	std::vector<int16> tone(11025);
	for (size_t i = 0; i < tone.size(); ++i)
		tone[i] = (int16)lrint(16384.0 * sin(2.0 * M_PI * 1000.0 * i / 22050.0));
	std::vector<uint8> toneWav = MakeWav(22050, 1, tone);
	// E: 0.5 s of 1 kHz at half scale (RMS 0.3536, -9.03 dBFS): 48 kHz stereo, 22.05 kHz mono
	std::vector<int16> pcm48(2 * 24000), pcm22(11025);
	for (size_t i = 0; i < 24000; ++i)
		pcm48[2 * i] = pcm48[2 * i + 1] = (int16)lrint(16384.0 * sin(2.0 * M_PI * 1000.0 * i / 48000.0));
	for (size_t i = 0; i < pcm22.size(); ++i)
		pcm22[i] = (int16)lrint(16384.0 * sin(2.0 * M_PI * 1000.0 * i / 22050.0));
	LTMacPcmStream *hPcm1 = NULL, *hPcm2 = NULL;
	int64 nPcm1Played = -1, nPcm2Played = -1;
	bool bPcm1Done = false, bPcm2Done = false;
	uint32 nPcmUnderruns = 0;

	// ---- run the timeline ----------------------------------------------------------------------------
	const int kBlock = LTMAC_SOUND_RATE / 100;   // 10 ms
	std::vector<float> capture;
	std::vector<float> block(2 * kBlock);
	HLTSOUND h2D = NULL, h3D = NULL;
	HSAMPLE hTone = NULL;
	double dur2D = 0.0, srcDur2D = 0.0;
	double srcEnd2D = SourceAudibleEnd(k2DSound, srcDur2D);
	int nPositions = 0;
	bool bA = false, bB = false, bBEnd = false, bC = false, bD1 = false, bD2 = false, bD3 = false, bE1 = false, bE2 = false;
	struct LivePhase { const char *name; double t0, t1; float peakL, peakR; };
	std::vector<LivePhase> live;
	auto livePhase = [&](const char *name, double t0, double t1) { live.push_back({ name, t0, t1, 0, 0 }); };
	livePhase("2D", 0.05, 1.0);
	livePhase("3D", tl.tB + 0.1, tl.tBEnd - 0.1);
	livePhase("stream", tl.tC + 0.2, tl.tC + tl.streamDur - 0.5);
	livePhase("pan-left", tl.tD2 + 0.05, tl.tD2 + 0.45);
	livePhase("pcm", tl.tE1 + 0.05, tl.tE1 + 0.45);
	size_t livePhaseIdx = 0;
	bool livePhaseOpen = false;

	uint32 wall0 = timeGetTime();
	uint64_t frame = 0;
	ltmac_sound_get_stats(&st);
	uint64_t deviceFrames0 = st.frames_rendered;
	for (;;)
	{
		double t = bOffline ? (double)frame / LTMAC_SOUND_RATE : (timeGetTime() - wall0) / 1000.0;
		if (t >= tl.tEnd)
			break;

		// --- events
		if (!bA && t >= tl.tA)
		{
			bA = true;
			PlaySoundInfo psi;
			PLAYSOUNDINFO_INIT(psi);
			psi.m_dwFlags = PLAYSOUND_LOCAL | PLAYSOUND_GETHANDLE | PLAYSOUND_CLIENT;
			snprintf(psi.m_szSoundName, sizeof(psi.m_szSoundName), "%s", k2DSound);
			psi.m_nPriority = 10;
			LTRESULT pr = pSM->PlaySound(&psi, h2D);
			LTFLOAT fDur = 0;
			if (pr == LT_OK)
				pSM->GetSoundDuration(h2D, fDur);
			dur2D = fDur;
			CSoundInstance *pInst = pr == LT_OK ? pSM->FindSoundInstance(h2D, true) : NULL;
			S32 total = 0;
			if (pInst && pInst->hMssSample)
				AIL_sample_ms_position(pInst->hMssSample, &total, NULL);
			Check("play-2D", pr == LT_OK && pInst && pInst->hMssSample && AIL_sample_status(pInst->hMssSample) == SMP_PLAYING,
				"%s: engine duration %.3f s, Miles sample %d ms, file %.3f s (audible to %.3f s)", k2DSound, fDur,
				(int)total, srcDur2D, srcEnd2D);
		}
		if (!bB && t >= tl.tB)
		{
			bB = true;
			PlaySoundInfo psi;
			PLAYSOUNDINFO_INIT(psi);
			psi.m_dwFlags = PLAYSOUND_3D | PLAYSOUND_LOOP | PLAYSOUND_GETHANDLE | PLAYSOUND_CLIENT;
			snprintf(psi.m_szSoundName, sizeof(psi.m_szSoundName), "%s", k3DSound);
			psi.m_nPriority = 10;
			psi.m_fInnerRadius = 50.0f;
			psi.m_fOuterRadius = 5000.0f;
			psi.m_vPosition.Init(k3DRadius, 0.0f, 0.0f);
			LTRESULT pr = pSM->PlaySound(&psi, h3D);
			CSoundInstance *pInst = pr == LT_OK ? pSM->FindSoundInstance(h3D, true) : NULL;
			Check("play-3D", pr == LT_OK && pInst && pInst->GetType() == SOUNDTYPE_3D && pInst->hMssSample,
				"%s: looping 3D instance, radius %.0f around the listener", k3DSound, k3DRadius);
		}
		if (bB && !bBEnd && h3D)
		{
			if (t >= tl.tBEnd)
			{
				bBEnd = true;
				pSM->KillSound(h3D);
				h3D = NULL;
			}
			else
			{
				double th = 2.0 * M_PI * (t - tl.tB) / (tl.tBEnd - tl.tB);
				LTVector p((float)(k3DRadius * cos(th)), 0.0f, (float)(k3DRadius * sin(th)));
				pSM->SetSoundPosition(h3D, &p);
				++nPositions;
			}
		}
		if (!bC && t >= tl.tC)
		{
			bC = true;
			pSM->PlayBackgroundStream(kStream, false, 0.0f);
			Check("play-stream", pSM->IsPlaying(), "PlayBackgroundStream(%s, no loop)", kStream);
		}
		if (!bD1 && t >= tl.tD1)
		{
			bD1 = true;
			pSM->StopBackgroundStream();
			hTone = AIL_allocate_sample_handle(g_hMssDigDriver);
			S32 ok = hTone ? AIL_set_sample_file(hTone, toneWav.data(), 0) : 0;
			if (ok)
			{
				AIL_set_sample_playback_rate(hTone, 44100);   // x2: 2 kHz, 0.25 s
				AIL_start_sample(hTone);
			}
			Check("tone", ok && AIL_sample_playback_rate(hTone) == 44100, "synthesized 1 kHz WAV on a free handle, rate x2");
		}
		if (!bD2 && t >= tl.tD2 && hTone)
		{
			bD2 = true;
			AIL_set_sample_file(hTone, toneWav.data(), 0);
			AIL_set_sample_volume_pan(hTone, 1.0f, 0.0f);   // hard left
			AIL_start_sample(hTone);
		}
		if (!bD3 && t >= tl.tD3 && hTone)
		{
			bD3 = true;
			AIL_set_sample_file(hTone, toneWav.data(), 0);
			AIL_set_sample_loop_block(hTone, 2205 * 2, 4410 * 2);  // [0.1 s, 0.2 s)
			AIL_set_sample_loop_count(hTone, 3);                  // -> 0.2 + 0.1 + 0.1 + 0.3 = 0.7 s
			AIL_start_sample(hTone);
		}

		if (!bE1 && t >= tl.tE1)
		{
			bE1 = true;
			hPcm1 = ltmac_pcm_open(48000, 2, 1);
			int n = hPcm1 ? ltmac_pcm_write(hPcm1, pcm48.data(), 24000) : 0;
			if (hPcm1)
			{
				ltmac_pcm_end(hPcm1);
				ltmac_pcm_pause(hPcm1, 0);
			}
			Check("pcm-open", hPcm1 && n == 24000 && ltmac_pcm_queued(hPcm1) == 24000 && ltmac_pcm_clock_running(),
				"PCM push stream 48 kHz stereo, 0.5 s queued, clock %s", ltmac_pcm_clock_running() ? "running" : "stopped");
		}
		if (bE1 && hPcm1 && !bPcm1Done && ltmac_pcm_finished(hPcm1))
		{
			bPcm1Done = true;
			nPcm1Played = ltmac_pcm_played(hPcm1);
			nPcmUnderruns += ltmac_pcm_underruns(hPcm1);
			ltmac_pcm_close(hPcm1);
			hPcm1 = NULL;
		}
		if (!bE2 && t >= tl.tE2)
		{
			bE2 = true;
			hPcm2 = ltmac_pcm_open(22050, 1, 1);
			if (hPcm2)
			{
				ltmac_pcm_set_gain(hPcm2, 16384.0f / 32768.0f);   // Bink volume 16384
				ltmac_pcm_write(hPcm2, pcm22.data(), (int)pcm22.size());
				ltmac_pcm_end(hPcm2);
				ltmac_pcm_pause(hPcm2, 0);
			}
		}
		if (bE2 && hPcm2 && !bPcm2Done && ltmac_pcm_finished(hPcm2))
		{
			bPcm2Done = true;
			nPcm2Played = ltmac_pcm_played(hPcm2);
			nPcmUnderruns += ltmac_pcm_underruns(hPcm2);
			ltmac_pcm_close(hPcm2);
			hPcm2 = NULL;
		}

		// --- live per-phase peaks
		if (!bOffline && livePhaseIdx < live.size())
		{
			LivePhase &ph = live[livePhaseIdx];
			if (!livePhaseOpen && t >= ph.t0)
			{
				ltmac_sound_reset_peaks();
				livePhaseOpen = true;
			}
			else if (livePhaseOpen && t >= ph.t1)
			{
				ltmac_sound_get_stats(&st);
				ph.peakL = st.peak_left;
				ph.peakR = st.peak_right;
				livePhaseOpen = false;
				++livePhaseIdx;
			}
		}

		pSM->Update();
		if (bOffline)
		{
			int n = ltmac_sound_render(block.data(), kBlock);
			if (n != kBlock)
			{
				Check("render", false, "ltmac_sound_render returned %d", n);
				break;
			}
			capture.insert(capture.end(), block.begin(), block.end());
			frame += (uint64_t)kBlock;
		}
		else
		{
			usleep(10000);
		}
	}
	uint32 wallMs = timeGetTime() - wall0;
	ltmac_sound_get_stats(&st);
	if (hTone)
		AIL_release_sample_handle(hTone);
	printf("  timeline: 2D %.1f s, 3D %.1f-%.1f s (%d positions), stream %.1f-%.1f s, tone tests %.1f-%.1f s; "
		"%.2f s of audio in %u ms\n", tl.tA, tl.tB, tl.tBEnd, nPositions, tl.tC, tl.tC + tl.streamDur, tl.tD, tl.tEnd,
		(double)(st.frames_rendered - deviceFrames0) / LTMAC_SOUND_RATE, (unsigned)wallMs);
	Check("underruns", st.stream_underruns == 0, "%u stream underruns, %u clipped frames", st.stream_underruns,
		st.clipped_frames);
	Check("pcm-clock", bPcm1Done && bPcm2Done && nPcm1Played == 24000 && nPcm2Played == 11025 && nPcmUnderruns == 0,
		"played-frame clock at the end: %lld/24000 (48 kHz), %lld/11025 (22.05 kHz), %u underruns",
		(long long)nPcm1Played, (long long)nPcm2Played, (unsigned)nPcmUnderruns);
	if (hPcm1) ltmac_pcm_close(hPcm1);
	if (hPcm2) ltmac_pcm_close(hPcm2);

	if (bOffline)
	{
		// ---- write, read back, analyse ---------------------------------------------------------------
		bool bWrote = WriteWavFile(wavPath.c_str(), capture);
		std::vector<float> x;
		int rate = 0, ch = 0;
		bool bRead = bWrote && ReadWavFile(wavPath.c_str(), x, rate, ch);
		size_t expectFrames = (size_t)frame;
		Check("wav", bRead && rate == LTMAC_SOUND_RATE && ch == 2 && x.size() / 2 == expectFrames,
			"%s: %zu frames (%.3f s) at %d Hz, %d ch; timeline %.3f s", wavPath.c_str(), x.size() / 2,
			(double)x.size() / 2 / LTMAC_SOUND_RATE, rate, ch, (double)expectFrames / LTMAC_SOUND_RATE);
		if (!bRead)
			_exit(g_nFailures);

		// A: 2D sound, centred, audible exactly as long as the file
		{
			Span a(x, tl.tA, tl.tB);
			double first = a.first(), last = a.last();
			double rl = a.rms(0), rr = a.rms(1);
			Check("2D-duration", first >= 0 && first < 0.02 && fabs(last - srcEnd2D) < 0.02 && fabs(dur2D - srcDur2D) < 0.002,
				"audible %.3f-%.3f s, file audible to %.3f s (engine duration %.3f s, file %.3f s)", first, last,
				srcEnd2D, dur2D, srcDur2D);
			Check("2D-centre", rl > 0.01 && fabs(rl - rr) / rl < 0.01, "RMS L %.4f R %.4f, peak %.3f", rl, rr, a.peak(0));
		}

		// B: 3D - balance (R-L)/(R+L) per 100 ms window against Miles' stereo speaker levels for the
		// source's direction (the position moves every 10 ms block: averaged over the window)
		{
			std::vector<double> bal, expect;
			bool allAudible = true;
			double maxErr = 0.0;
			for (double t0 = tl.tB + 0.05; t0 + 0.1 <= tl.tBEnd - 0.05; t0 += 0.1)
			{
				Span w(x, t0, t0 + 0.1);
				double l = w.rms(0), rr = w.rms(1);
				if (l + rr < 0.005)
					allAudible = false;
				bal.push_back(l + rr > 0 ? (rr - l) / (rr + l) : 0.0);
				double el = 0, er = 0;
				for (int k = 0; k < 10; ++k)
				{
					double th = 2.0 * M_PI * (t0 + 0.005 + 0.01 * k - tl.tB) / (tl.tBEnd - tl.tB);
					double gl, gr;
					MilesStereoLevels(cos(th), sin(th), gl, gr);
					el += gl * gl;
					er += gr * gr;
				}
				el = sqrt(el / 10);
				er = sqrt(er / 10);
				expect.push_back((er - el) / (er + el));
				maxErr = std::max(maxErr, fabs(bal.back() - expect.back()));
			}
			printf("  3D balance (R-L)/(R+L), 100 ms windows (Miles):");
			for (size_t i = 0; i < bal.size(); i += 4)
				printf(" %+.2f(%+.2f)", bal[i], expect[i]);
			printf("\n");
			// quarter points: right (start), front, left, behind
			auto balAt = [&](double frac) {
				Span w(x, tl.tB + frac * (tl.tBEnd - tl.tB) - 0.05, tl.tB + frac * (tl.tBEnd - tl.tB) + 0.05);
				double l = w.rms(0), rr = w.rms(1);
				return (rr - l) / (rr + l);
			};
			double bR = balAt(0.02), bF = balAt(0.25), bL = balAt(0.5), bBk = balAt(0.75);
			Check("3D-pan", allAudible && maxErr < 0.05,
				"balance follows Miles' speaker levels within %.3f: right %+.2f, front %+.2f, left %+.2f, behind %+.2f",
				maxErr, bR, bF, bL, bBk);
			Span front(x, tl.tB + 0.95, tl.tB + 1.05), back(x, tl.tB + 2.95, tl.tB + 3.05);
			Check("3D-rear", back.rms(0) < front.rms(0), "behind quieter than in front: RMS %.4f vs %.4f",
				back.rms(0), front.rms(0));
			Span after(x, tl.tBEnd + 0.03, tl.tC);
			Check("3D-kill", after.last() < 0, "silent after KillSound (peak %.5f)", std::max(after.peak(0), after.peak(1)));
		}

		// C: streamed MP3 - sound for the stream's duration, then silence
		{
			Span c(x, tl.tC, tl.tD - 0.01);
			double first = c.first(), last = c.last(0.0005);
			int windows = 0, audible = 0;
			for (double t0 = tl.tC + 0.1; t0 + 0.1 <= tl.tC + tl.streamDur - 0.3; t0 += 0.1, ++windows)
			{
				Span w(x, t0, t0 + 0.1);
				if (w.rms(0) + w.rms(1) > 0.002)
					++audible;
			}
			double endRel = last - tl.tC;
			Check("stream", first >= 0 && first - tl.tC < 0.1 && audible >= windows * 9 / 10 && endRel > tl.streamDur - 0.6 &&
				endRel < tl.streamDur + 0.1,
				"MP3 audible %.3f-%.3f s (%d/%d windows), ends %.3f s after start, stream %.3f s; RMS L %.4f R %.4f",
				first, last, audible, windows, endRel, tl.streamDur, c.rms(0), c.rms(1));
		}

		// D: Miles features through the API directly
		{
			Span d1(x, tl.tD1, tl.tD2 - 0.01);
			double f = Span(x, tl.tD1 + 0.02, tl.tD1 + 0.22).frequency();
			double dur = d1.last(0.01) - d1.first(0.01);
			Check("pitch", fabs(f - 2000.0) < 20.0 && fabs(dur - 0.25) < 0.005,
				"playback rate x2: %.1f Hz (1 kHz tone), %.4f s (0.5 s tone)", f, dur);
			Span d2(x, tl.tD2, tl.tD3 - 0.01);
			double durL = d2.last(0.01) - d2.first(0.01);
			Span d2mid(x, tl.tD2 + 0.05, tl.tD2 + 0.45);   // inside the 0.5 s tone: RMS of the sine 0.354
			Check("pan", fabs(d2mid.rms(0) - 0.3536) < 0.01 && d2.peak(1) < 1e-4 && fabs(durL - 0.5) < 0.005,
				"pan 0: RMS L %.4f (sine 0.354), peak R %.6f, %.4f s", d2mid.rms(0), d2.peak(1), durL);
			Span d3(x, tl.tD3, tl.tE1 - 0.01);
			double durLoop = d3.last(0.01) - d3.first(0.01);
			Check("loop-block", fabs(durLoop - 0.7) < 0.005, "loop block [0.1, 0.2) s x3: %.4f s (expected 0.700)",
				durLoop);
		}

		// E: PCM push streams (Bink movie sound) - level within 0.5 dB, 1 kHz, 0.5 s, both channels
		{
			const double kSineDb = 20.0 * log10(0.5 / sqrt(2.0));   // -9.03 dBFS
			Span e1(x, tl.tE1, tl.tE2 - 0.01), e1mid(x, tl.tE1 + 0.05, tl.tE1 + 0.45);
			double db1L = 20.0 * log10(e1mid.rms(0) + 1e-12), db1R = 20.0 * log10(e1mid.rms(1) + 1e-12);
			double f1 = e1mid.frequency(), dur1 = e1.last(0.01) - e1.first(0.01);
			Check("pcm-48k", fabs(db1L - kSineDb) < 0.5 && fabs(db1R - kSineDb) < 0.5 && fabs(f1 - 1000.0) < 10.0 &&
				fabs(dur1 - 0.5) < 0.005,
				"48 kHz stereo -> 44.1 kHz: RMS L %.2f R %.2f dBFS (sine %.2f), %.1f Hz, %.4f s", db1L, db1R, kSineDb, f1, dur1);
			Span e2(x, tl.tE2, tl.tEnd), e2mid(x, tl.tE2 + 0.05, tl.tE2 + 0.45);
			double db2L = 20.0 * log10(e2mid.rms(0) + 1e-12), db2R = 20.0 * log10(e2mid.rms(1) + 1e-12);
			double f2 = e2mid.frequency(), dur2 = e2.last(0.005) - e2.first(0.005);
			double want2 = kSineDb + 20.0 * log10(0.5);
			Check("pcm-gain", fabs(db2L - want2) < 0.5 && fabs(db2R - want2) < 0.5 && fabs(f2 - 1000.0) < 10.0 &&
				fabs(dur2 - 0.5) < 0.005,
				"22.05 kHz mono, gain 16384/32768: RMS L %.2f R %.2f dBFS (expected %.2f), %.1f Hz, %.4f s", db2L, db2R,
				want2, f2, dur2);
		}
	}
	else
	{
		double played = (double)(st.frames_rendered - deviceFrames0) / LTMAC_SOUND_RATE;
		double wall = wallMs / 1000.0;
		Check("device", st.device_open && played > wall * 0.9 && played < wall * 1.1,
			"\"%s\": mixer produced %.2f s of audio in %.2f s wall time", st.device_name, played, wall);
		for (const LivePhase &ph : live)
		{
			bool ok = ph.peakL > 0.01 || ph.peakR > 0.01;
			if (!strcmp(ph.name, "pan-left"))
				ok = ph.peakL > 0.3 && ph.peakR < 1e-4;
			Check("live", ok, "%-8s %.1f-%.1f s: peak L %.3f R %.3f", ph.name, ph.t0, ph.t1, ph.peakL, ph.peakR);
		}
	}

	// ---- shutdown through the engine ---------------------------------------------------------------------
	pSM->Term();
	ltmac_sound_get_stats(&st);
	Check("term", st.drivers_open == 0 && st.device_open == 0, "CSoundMgr::Term: %d drivers, device %s", st.drivers_open,
		st.device_open ? "open" : "closed");

	printf("ca_sound_test: %s (%d failure%s)\n", g_nFailures ? "FAILED" : "all checks passed", g_nFailures,
		g_nFailures == 1 ? "" : "s");
	fflush(stdout);
	_exit(g_nFailures);
}
