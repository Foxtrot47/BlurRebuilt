#include "stdafx.h"

// [Blur2PC] See FreedomModSound.h.
#include <GameLogic/FreedomMod/FreedomMod.h>
#include <GameLogic/FreedomMod/FreedomModSound.h>
#include <system/debug/Blur2PCAutomation.h>
#include <mutex>
#include <vector>
#include <cmath>

namespace Audio { typedef void (*ExtraMix)(F32* out, U32 frames, U32 channels, U32 rate); void SetExtraMix(ExtraMix mix); }	// engine_pc.cpp

namespace Game
{
namespace FreedomModSound
{

namespace
{
	const float Tau = 6.2831853f;

	// the player's own recording for the railgun
	struct Recording
	{
		std::vector<short> samples;		// pairs
		float rate, shot;				// Hz; seconds to the shot
		Recording() : rate(0), shot(0) {}
		float Length() const { return samples.size() / 2 / Maths::Max(rate, 1.f); }
		bool Load(const char* path)
		{
			FILE* file = fopen(path, "rb");
			if (!file)
				return false;
			unsigned char head[12], chunk[8], format[16] = {};
			bool good = fread(head, 1, 12, file) == 12 && !memcmp(head, "RIFF", 4) && !memcmp(head + 8, "WAVE", 4);
			while (good && fread(chunk, 1, 8, file) == 8)
			{
				const U32 size = chunk[4] | chunk[5] << 8 | chunk[6] << 16 | (U32)chunk[7] << 24;
				if (!memcmp(chunk, "fmt ", 4) && size >= 16)
				{
					good = fread(format, 1, 16, file) == 16;
					fseek(file, size - 16 + (size & 1), SEEK_CUR);
				}
				else if (!memcmp(chunk, "data", 4))
				{
					const int channels = format[2], bits = format[14];
					rate = (float)(format[4] | format[5] << 8 | format[6] << 16);
					if (bits != 16 || channels < 1 || channels > 2 || rate < 8000.f || size > 64u << 20)
						break;
					std::vector<short> read(size / 2);
					read.resize(fread(&read[0], 2, read.size(), file));
					for (size_t i = 0; i + channels <= read.size(); i += channels)
					{
						samples.push_back(read[i]);
						samples.push_back(read[i + channels - 1]);
					}
					break;
				}
				else
					fseek(file, size + (size & 1), SEEK_CUR);
			}
			fclose(file);
			// the shot: where ten milliseconds are the most louder than the fifty before them
			const size_t part = (size_t)(rate * 0.01f) * 2;
			std::vector<float> loud;
			for (size_t i = 0; part && i + part <= samples.size(); i += part)
			{
				float sum = 0.f;
				for (size_t k = i; k < i + part; ++k) sum += (float)samples[k] * samples[k];
				loud.push_back(sqrtf(sum / part));
			}
			float best = 0.f;
			for (size_t i = 5; i < loud.size(); ++i)
			{
				const float rise = loud[i] - 0.2f * (loud[i - 1] + loud[i - 2] + loud[i - 3] + loud[i - 4] + loud[i - 5]);
				if (rise > best) { best = rise; shot = i * 0.01f; }
			}
			return !samples.empty();
		}
		void At(const float seconds, float& l, float& r) const
		{
			const float place = seconds * rate;
			const size_t i = (size_t)Maths::Max(place, 0.f);
			if (place < 0.f || 2 * i + 3 >= samples.size())
				return;
			const float t = place - i, scale = 1.f / 32768.f;
			l = (samples[2 * i] * (1.f - t) + samples[2 * i + 2] * t) * scale;
			r = (samples[2 * i + 1] * (1.f - t) + samples[2 * i + 3] * t) * scale;
		}
	};
	Recording g_Rail;			// read before the mix is connected, then never changed

	struct Blast { Shot shot; float left, right, cut; };
	std::mutex g_Lock;			// guards the three below
	Scene g_Next;
	bool g_Fresh = false;
	std::vector<Blast> g_Blasts;

	// ---- from here on only the output thread
	U32 g_Seed = 0x1234567;
	float White()
	{
		g_Seed ^= g_Seed << 13; g_Seed ^= g_Seed >> 17; g_Seed ^= g_Seed << 5;
		return (float)(S32)g_Seed * (1.f / 2147483648.f);
	}
	struct LowPass
	{
		float at;
		LowPass() : at(0) {}
		float operator()(const float in, const float hz, const float step) { return at += (in - at) * (1.f - expf(-Tau * hz * step)); }
	};
	// moves towards its goal within about the given seconds, so nothing clicks
	struct Smooth
	{
		float at;
		Smooth() : at(0) {}
		float operator()(const float goal, const float seconds, const float step) { return at += (goal - at) * Min1(step / seconds); }
		static float Min1(const float v) { return v < 1.f ? v : 1.f; }
	};

	struct MotorVoice
	{
		Motor heard;
		bool alive, wanted;
		float age, crackle, whine;
		Smooth left, right, cut, pitch;
		LowPass body1, body2, hiss, rumble, flutter, airLeft, air2;
		MotorVoice() : heard(), alive(false), wanted(false), age(0), crackle(0), whine(0) {}

		void Add(float& l, float& r, const float step)
		{
			const float gainLeft = left(wanted ? heard.left : 0.f, 0.03f, step), gainRight = right(wanted ? heard.right : 0.f, 0.03f, step);
			const float bend = pitch(heard.pitch, 0.05f, step), air = cut(heard.cut, 0.05f, step);
			const float n = White();
			// ignition: a kick that opens the motor's roar from dark to bright
			const float kick = expf(-age / 0.16f), open = 1.f - 0.75f * expf(-age / 0.07f);
			const float roar = body2(body1(n, 1100.f * bend * open, step), 1500.f * bend * open, step) * 3.2f;
			const float rush = (n - hiss(n, 2600.f * bend, step)) * 0.28f * open;
			const float low = rumble(White(), 95.f * bend, step) * 7.f;
			const float shake = 0.8f + flutter(White(), 24.f, step) * 9.f;
			if (White() > 1.f - 90.f * step)	// about 45 a second
				crackle = White() * 1.6f;
			crackle *= 1.f - 900.f * step;
			whine += 640.f * bend * step;
			whine -= floorf(whine);
			float s = (roar + rush + crackle) * shake + low * (0.8f + 1.6f * kick) + 0.05f * sinf(Tau * whine);
			s = tanhf(s * (0.55f + 1.1f * kick));
			s = air2(airLeft(s, air, step), air, step);
			l += s * gainLeft;
			r += s * gainRight;
			age += step;
			if (!wanted && gainLeft + gainRight < 0.0005f)
				alive = false;
		}
	};
	struct BlastVoice
	{
		Blast blast;
		float age, phase, second;
		LowPass a, b, tail, air;
		float Length() const { return blast.shot == Shot_RailFire && !g_Rail.samples.empty() ? g_Rail.Length() - g_Rail.shot : 2.6f; }
		void Add(float& l, float& r, const float step)
		{
			if (!g_Rail.samples.empty() && (blast.shot == Shot_RailCharge || blast.shot == Shot_RailFire))
			{
				float a = 0.f, b = 0.f;
				const bool charging = blast.shot == Shot_RailCharge;
				if (!charging || age < C_FreedomMod::RailCharge())
					g_Rail.At(g_Rail.shot + age - (charging ? C_FreedomMod::RailCharge() : 0.f), a, b);
				const float edge = charging ? Smooth::Min1(age * 30.f) : 1.f;
				l += 1.9f * edge * air(a, blast.cut, step) * blast.left;
				r += 1.9f * edge * tail(b, blast.cut, step) * blast.right;
				age += step;
				return;
			}
			if (blast.shot != Shot_Boom)
			{
				float s = 0.f;
				if (blast.shot == Shot_Gas)
				{
					const float m = White(), hiss = m - a(m, 900.f, step);
					phase += (62.f + 90.f * expf(-age / 0.04f)) * step;
					s = 0.8f * tanhf(1.6f * (0.9f * sinf(Tau * phase) * expf(-age / 0.09f) + b(m, 1400.f, step) * 2.f * expf(-age / 0.07f) + 0.35f * hiss * expf(-age / 0.22f)));
				}
				else if (blast.shot == Shot_RailCharge)
				{
					// coils that wind up: a whine over a hum, trembling faster and faster
					const float t = age / C_FreedomMod::RailCharge();
					if (t < 1.f)
					{
						phase += (180.f + 1500.f * t * t) * step;
						second += (92.f + 60.f * t) * step;
						const float tremble = 0.75f + 0.25f * sinf(Tau * (9.f + 26.f * t) * age);
						s = tremble * (0.16f + 0.34f * t) * (sinf(Tau * phase) + 0.4f * sinf(Tau * 2.01f * phase) + 0.25f * sinf(Tau * 3.98f * phase)) + 0.3f * t * tanhf(4.f * sinf(Tau * second)) + 0.2f * t * t * White();
						s *= Smooth::Min1(age * 60.f) * Smooth::Min1((1.f - t) * 80.f);
					}
				}
				else
				{
					// the crack, the blow behind it, rails that ring, and electricity that dies away
					const float n = White(), bright = n - a(n, 1800.f, step);
					phase += (31.f + 120.f * expf(-age / 0.035f)) * step;
					const float crack = 2.6f * n * expf(-age / 0.012f) + 1.2f * bright * expf(-age / 0.09f);
					const float blow = 1.5f * sinf(Tau * phase) * expf(-age / 0.3f) + b(n, 260.f, step) * 5.f * expf(-age / 0.45f);
					const float ring = expf(-age / 0.35f) * (0.3f * sinf(Tau * 1187.f * age) + 0.22f * sinf(Tau * 2113.f * age) + 0.16f * sinf(Tau * 3371.f * age)) * (0.7f + 0.3f * sinf(Tau * 23.f * age));
					if (White() > 1.f - 2.f * (30.f + 220.f * expf(-age / 0.4f)) * step)
						second = White() * 1.4f;
					second *= 1.f - Smooth::Min1(700.f * step);
					s = 1.15f * tanhf(1.5f * (crack + blow + ring + second * expf(-age / 0.6f) + tail(n, 90.f, step) * 6.f * expf(-age / 0.9f))) * Smooth::Min1((2.6f - age) * 4.f);
				}
				s = air(s, blast.cut, step);
				l += s * blast.left;
				r += s * blast.right;
				age += step;
				return;
			}
			const float n = White(), hz = 120.f + 3800.f * expf(-age / 0.11f);
			phase += (34.f + 50.f * expf(-age / 0.09f)) * step;
			float s = b(a(n, hz, step), hz * 1.5f, step) * 3.f * expf(-age / 0.32f) + tail(n, 130.f, step) * 5.f * expf(-age / 0.7f) + 0.9f * sinf(Tau * phase) * expf(-age / 0.28f);
			s = tanhf(s * 1.6f) * Smooth::Min1((2.6f - age) * 4.f);
			s = air(s, blast.cut, step);
			l += s * blast.left;
			r += s * blast.right;
			age += step;
		}
	};

	Scene g_Scene;
	float g_Quiet = 1.f;	// seconds since the last description
	MotorVoice g_Motors[Scene::Motors + 4];
	std::vector<BlastVoice> g_BlastVoices;
	Smooth g_Volume, g_Seek, g_Warn, g_Deny;
	float g_DenyPhase = 0.f;
	float g_SeekClock = 0.f, g_SeekPhase = 0.f, g_WarnClock = 0.f, g_WarnPhase = 0.f;

	float Reed(const float phase, const float second, const float third) { return sinf(Tau * phase) + second * sinf(2 * Tau * phase) + third * sinf(3 * Tau * phase); }

	void Listen()
	{
		if (!g_Lock.try_lock())
			return;		// the next block will do
		if (g_Fresh)
		{
			g_Fresh = false;
			g_Quiet = 0.f;
			g_Scene = g_Next;
			for (MotorVoice& voice : g_Motors)
				voice.wanted = false;
			for (int i = 0; i < g_Scene.motors; ++i)
			{
				MotorVoice* voice = NULL;
				for (MotorVoice& v : g_Motors) if (v.alive && v.heard.id == g_Scene.motor[i].id) voice = &v;
				if (!voice)
					for (MotorVoice& v : g_Motors) if (!v.alive) { v = MotorVoice(); v.alive = true; v.cut.at = g_Scene.motor[i].cut; v.pitch.at = g_Scene.motor[i].pitch; voice = &v; break; }
				if (voice) { voice->heard = g_Scene.motor[i]; voice->wanted = true; }
			}
		}
		for (const Blast& blast : g_Blasts)
			if (g_BlastVoices.size() < 10)
			{
				BlastVoice voice;
				voice.blast = blast; voice.age = voice.phase = voice.second = 0.f;
				g_BlastVoices.push_back(voice);
			}
		g_Blasts.clear();
		g_Lock.unlock();
	}

	void Mix(F32* out, U32 frames, U32 channels, U32 rate)
	{
		Listen();
		if (channels < 2 || !rate)
			return;
		const float step = 1.f / rate;
		for (U32 i = 0; i < frames; ++i, out += channels)
		{
			g_Quiet += step;
			const bool heard = g_Quiet < 0.25f;		// paused or no race otherwise
			float left = 0.f, right = 0.f;
			for (MotorVoice& voice : g_Motors)
				if (voice.alive)
				{
					if (!heard) voice.wanted = false;
					voice.Add(left, right, step);
				}
			for (BlastVoice& voice : g_BlastVoices)
				voice.Add(left, right, step);

			// seeker: short, dry pips of one pitch that crowd together and run into a steady tone of the same pitch
			const bool steady = g_Scene.lock >= 1.f;
			const float gap = 0.2f - 0.11f * g_Scene.lock;
			g_SeekClock += step;
			if (g_SeekClock >= gap) g_SeekClock -= gap;
			const bool sounding = heard && g_Scene.seeking && (steady || g_SeekClock < 0.05f);
			const float level = g_Seek(!sounding ? 0.f : steady ? (g_Scene.lockAge < 1.3f ? 0.15f : 0.05f) : 0.13f, sounding && steady && g_Scene.lockAge >= 1.3f ? 0.3f : 0.003f, step);
			g_SeekPhase += 1650.f * step;
			g_SeekPhase -= floorf(g_SeekPhase);
			const float seeker = level * Reed(g_SeekPhase, 0.06f, 0.28f);
			g_DenyPhase += 330.f * step;
			g_DenyPhase -= floorf(g_DenyPhase);
			const float no = g_Deny(heard && g_Scene.denied ? 0.13f : 0.f, 0.004f, step) * Reed(g_DenyPhase, 0.5f, 0.4f);

			// incoming: two alternating pitches, higher and harsher than the seeker
			const float beat = 0.19f - 0.14f * g_Scene.incoming;
			g_WarnClock += step;
			if (g_WarnClock >= 2.f * beat) g_WarnClock -= 2.f * beat;
			const bool second = g_WarnClock >= beat;
			const float into = second ? g_WarnClock - beat : g_WarnClock;
			const bool warning = heard && g_Scene.incoming > 0.f && (g_Scene.incoming > 0.9f || into < beat * 0.65f);
			const float loud = g_Warn(warning ? 0.1f + 0.06f * g_Scene.incoming : 0.f, 0.003f, step);
			g_WarnPhase += (second ? 1850.f : 2450.f) * step;
			g_WarnPhase -= floorf(g_WarnPhase);
			const float alarm = loud * Reed(g_WarnPhase, 0.15f, 0.45f);

			const float volume = g_Volume(g_Scene.volume, 0.05f, step);
			out[0] += (left * 0.55f + seeker + alarm + no) * volume;
			out[1] += (right * 0.55f + seeker + alarm + no) * volume;
		}
		for (size_t i = 0; i < g_BlastVoices.size();)
			if (g_BlastVoices[i].age > g_BlastVoices[i].Length()) g_BlastVoices.erase(g_BlastVoices.begin() + i); else ++i;
#ifndef CFG_GOLD
		static FILE* record = getenv("BLUR_FREEDOM_WAV") ? fopen(getenv("BLUR_FREEDOM_WAV"), "wb") : NULL;	// raw floats, for checks
		if (record)
			fwrite(out - frames * channels, sizeof(F32), frames * channels, record);
#endif
	}
}

void Play(const Scene& scene)
{
	static bool connected = false;
	if (!connected)
	{
		connected = true;
		char path[MAX_PATH] = {};
		GetModuleFileNameA(NULL, path, MAX_PATH);
		if (char* name = strrchr(path, '\\'))
			strcpy_s(name + 1, path + MAX_PATH - name - 1, "sounds\\railgun.wav");
		const bool own = g_Rail.Load(path);
		Blur2PCAutomation::LogF("Freedom Mod: railgun sound %s, shot at %.2f of %.2f s", own ? path : "generated", g_Rail.shot, g_Rail.Length());
		Audio::SetExtraMix(&Mix);
	}
	std::lock_guard<std::mutex> lock(g_Lock);
	g_Next = scene;
	g_Fresh = true;
}
void Once(const Shot shot, const float left, const float right, const float cut)
{
	const Blast blast = { shot, left, right, cut };
	std::lock_guard<std::mutex> lock(g_Lock);
	g_Blasts.push_back(blast);
}
void Silence()
{
	std::lock_guard<std::mutex> lock(g_Lock);
	g_Next = Scene();
	g_Fresh = true;
	g_Blasts.clear();
}

} // namespace FreedomModSound
} // namespace Game
