#include "stdafx.h"

// [Blur2PC] See FreedomMod.h: how the weapons look. The game's data has no models for them, so
// they are built here from cylinders and boxes, lit per vertex, and drawn with the
// engine's basic shaders into the scene.
#include <Game/Game.h>
#include <Game/GameActors/Vehicles/VehicleActor.h>
#include <Game/GameActors/VehicleLogic/VehicleLogicActor.h>
#include <GameLogic/FreedomMod/FreedomModCommon.h>
#include <GameLogic/Layers/RaceBookLayer.h>
#include <GameLogic/Layers/RaceLogicLayer.h>
#include <GameApp.h>
#include <display/device/Device.h>
#include <display/shaders/vsConstants.h>
#include <display/render/BasicRender.h>
#include <display/texture/Texture2D.h>
#include <world_render/ModelInstance.h>
#include <algorithm>
#include <cmath>

namespace Game
{

using namespace FreedomModCommon;

namespace
{
	const float DrawDistance = 220.f;

	struct Solid { float x, y, z, r, g, b, a; };			// C_BasicRenderColouredVertex3D
	struct Sprite { float x, y, z, r, g, b, a, u, v; };	// C_BasicRenderTexturedVertex3D

	// Lit triangles.
	struct Builder
	{
		std::vector<Solid> out;
		V3 eye, toSun, sun, sky;

		V3 Shade(const V3& at, const V3& normal, const V3& paint, const float shine) const
		{
			const V3 view = Unit(eye - at);
			const float facing = Clamp01(Dot(normal, toSun)), up = 0.5f + 0.5f * normal.y;
			const float highlight = shine * powf(Clamp01(Dot(normal, Unit(view + toSun))), 40.f);
			const float edge = shine * 0.35f * powf(1.f - Clamp01(Dot(normal, view)), 4.f);
			const V3 light = sun * facing + sky * (0.3f + 0.7f * up);
			return V3(paint.x * light.x + sun.x * highlight + sky.x * edge, paint.y * light.y + sun.y * highlight + sky.y * edge, paint.z * light.z + sun.z * highlight + sky.z * edge);
		}
		void Vertex(const V3& at, const V3& c) { const Solid s = { at.x, at.y, at.z, c.x, c.y, c.z, 1.f }; out.push_back(s); }
		void Quad(const V3* p, const V3* n, const V3& paint, const float shine)
		{
			V3 c[4];
			for (int i = 0; i < 4; ++i) c[i] = Shade(p[i], n[i], paint, shine);
			const int order[] = { 0, 1, 2, 0, 2, 3 };
			for (int i = 0; i < 6; ++i) Vertex(p[order[i]], c[order[i]]);
		}
		// a round piece along the frame's z, from z0 with radius r0 to z1 with r1; caps where asked
		void Tube(const Frame& f, const float x, const float y, const float z0, const float r0, const float z1, const float r1, const int sides, const V3& paint, const float shine, const bool caps = true)
		{
			const V3 a = f.Point(x, y, z0), b = f.Point(x, y, z1);
			const float slope = (r0 - r1) / Maths::Max(fabsf(z1 - z0), 0.001f);
			const auto around = [&](const int i) { const float t = 2.f * Pi * i / sides; return f.x * cosf(t) + f.y * sinf(t); };
			for (int i = 0; i < sides; ++i)
			{
				const V3 d0 = around(i), d1 = around(i + 1);
				const V3 n0 = Unit(d0 + f.z * slope), n1 = Unit(d1 + f.z * slope);
				const V3 p[] = { a + d0 * r0, a + d1 * r0, b + d1 * r1, b + d0 * r1 }, n[] = { n0, n1, n1, n0 };
				Quad(p, n, paint, shine);
				for (int end = 0; caps && end < 2; ++end)
				{
					const V3 centre = end ? b : a, normal = end ? f.z : f.z * -1.f, c = Shade(centre, normal, paint, shine * 0.5f);
					const float r = end ? r1 : r0;
					if (r < 0.005f) continue;
					Vertex(centre, c); Vertex(centre + d0 * r, c); Vertex(centre + d1 * r, c);
				}
			}
		}
		void Box(const Frame& f, const V3& centre, const V3& half, const V3& paint, const float shine)
		{
			const V3 axes[] = { f.x * half.x, f.y * half.y, f.z * half.z }, at = f.Point(centre.x, centre.y, centre.z);
			for (int s = 0; s < 6; ++s)
			{
				const float sign = s & 1 ? 1.f : -1.f;
				const V3 out = axes[s / 2] * sign, u = axes[(s / 2 + 1) % 3], v = axes[(s / 2 + 2) % 3], normal = Unit(out);
				const V3 p[] = { at + out - u - v, at + out + u - v, at + out + u + v, at + out - u + v }, n[] = { normal, normal, normal, normal };
				Quad(p, n, paint, shine);
			}
		}
		void Lamp(const V3& at, const float size, const V3& colour)	// shines by itself
		{
			const V3 x(size, 0, 0), y(0, size, 0), z(0, 0, size);
			const V3 tips[] = { at + x, at + z, at - x, at - z };
			for (int i = 0; i < 4; ++i)
				for (int s = -1; s <= 1; s += 2) { Vertex(at + y * (float)s, colour); Vertex(tips[i], colour); Vertex(tips[(i + 1) % 4], colour); }
		}
	};

	const V3 Steel(0.34f, 0.35f, 0.37f), Dark(0.05f, 0.052f, 0.058f), Olive(0.14f, 0.16f, 0.085f), White(0.62f, 0.62f, 0.6f), Red(0.5f, 0.035f, 0.025f), Copper(0.5f, 0.22f, 0.09f), Blue(0.03f, 0.13f, 0.5f), Yellow(0.65f, 0.42f, 0.03f), Brass(0.55f, 0.38f, 0.12f);

	// After the FGM-148 Javelin: 1.1 m long, 12.7 cm thick. `fins` 0 to 1: folded in the tube, out in flight.
	void Missile(Builder& b, const Frame& f, const float fins)
	{
		const V3 green(0.52f, 0.52f, 0.4f), band(1.3f, 0.95f, 0.15f), Dark(0.16f, 0.16f, 0.17f);
		b.Tube(f, 0, 0, -0.5f, 0.0635f, 0.4f, 0.0635f, 14, green, 0.35f);
		b.Tube(f, 0, 0, 0.4f, 0.0635f, 0.5f, 0.055f, 14, Dark, 0.7f, false);
		b.Tube(f, 0, 0, 0.5f, 0.055f, 0.56f, 0.03f, 14, Dark, 1.f);		// seeker window
		b.Tube(f, 0, 0, 0.3f, 0.065f, 0.325f, 0.065f, 14, band, 0.3f, false);
		b.Tube(f, 0, 0, -0.1f, 0.065f, -0.08f, 0.065f, 14, Dark, 0.4f, false);
		b.Tube(f, 0, 0, -0.55f, 0.05f, -0.5f, 0.042f, 12, Dark, 0.3f);
		for (int i = 0; i < 12 && fins > 0.f; ++i)	// eight wings amidships, four fins at the tail
		{
			const bool tail = i >= 8;
			const float t = tail ? Pi * (0.25f + 0.5f * i) : Pi * 0.25f * i, span = (tail ? 0.075f : 0.055f) * fins;
			Frame fin = f;
			fin.x = f.x * cosf(t) + f.y * sinf(t);
			fin.y = f.y * cosf(t) - f.x * sinf(t);
			b.Box(fin, V3(0.0635f + span, 0, tail ? -0.45f : -0.02f), V3(span, 0.004f, tail ? 0.045f : 0.06f), Dark, 0.4f);
		}
	}

	// the launch tube, and the arm that holds it, from the middle of the boot
	void Launcher(Builder& b, const Frame& f, const V3& root)
	{
		const V3 green(0.4f, 0.41f, 0.3f), Dark(0.12f, 0.12f, 0.13f);
		b.Tube(f, 0, 0, -0.6f, 0.08f, 0.6f, 0.08f, 16, green, 0.3f);
		b.Tube(f, 0, 0, 0.52f, 0.105f, 0.64f, 0.105f, 16, Dark, 0.3f);		// end rings
		b.Tube(f, 0, 0, -0.64f, 0.105f, -0.52f, 0.105f, 16, Dark, 0.3f);
		b.Tube(f, 0, 0, 0.62f, 0.07f, 0.645f, 0.07f, 16, V3(0.01f, 0.01f, 0.01f), 0.f);	// open end
		b.Box(f, V3(0, 0, 0.05f), V3(0.1f, 0.1f, 0.05f), Dark, 0.5f);
		Frame arm = f;
		const V3 way = f.at - root;
		arm.at = root + way * 0.5f;
		arm.z = Unit(way);
		arm.x = Unit(Cross(fabsf(arm.z.y) < 0.9f ? V3(0, 1, 0) : V3(1, 0, 0), arm.z));
		arm.y = Cross(arm.z, arm.x);
		b.Box(arm, V3(0, 0, 0), V3(0.035f, 0.035f, 0.5f * Length(way)), Steel, 0.6f);
		b.Tube(arm, 0, 0, -0.5f * Length(way), 0.055f, 0.05f, 0.05f, 10, Dark, 0.6f);	// piston
	}

	Frame Mount(const Frame& car, const V3& size, const float rise, const bool backwards)
	{
		Frame f = car;
		f.at = car.Point(0.f, size.y - 0.35f * (1.f - rise), -0.1f);
		if (backwards) { f.z = f.z * -1.f; f.x = f.x * -1.f; }
		return f;
	}

	void Minigun(Builder& b, const Frame& f, const float spin, const float heat)
	{
		b.Box(f, V3(0, 0.03f, 0), V3(0.24f, 0.03f, 0.3f), Dark, 0.3f);
		b.Tube(f, 0, 0.24f, -0.12f, 0.03f, 0.12f, 0.03f, 8, Dark, 0.3f);
		b.Box(f, V3(-0.1f, 0.14f, 0), V3(0.018f, 0.12f, 0.06f), Steel, 0.5f);
		b.Box(f, V3(0.1f, 0.14f, 0), V3(0.018f, 0.12f, 0.06f), Steel, 0.5f);
		b.Tube(f, 0, 0.25f, -0.38f, 0.09f, 0.14f, 0.105f, 14, Dark, 0.6f);
		b.Tube(f, 0.24f, 0.16f, -0.22f, 0.13f, 0.1f, 0.13f, 14, Olive, 0.3f);	// rounds
		b.Box(f, V3(0.14f, 0.2f, -0.04f), V3(0.07f, 0.03f, 0.05f), Brass, 0.7f);
		for (int i = 0; i < 6; ++i)
		{
			const float t = spin + 2.f * Pi * i / 6;
			b.Tube(f, 0.058f * cosf(t), 0.25f + 0.058f * sinf(t), 0.14f, 0.02f, 0.95f, 0.02f, 7, Mix(Steel, V3(1.4f, 0.35f, 0.08f), heat * 0.35f), 0.7f);
		}
		b.Tube(f, 0, 0.25f, 0.45f, 0.088f, 0.49f, 0.088f, 14, Dark, 0.6f);
		b.Tube(f, 0, 0.25f, 0.84f, 0.088f, 0.88f, 0.088f, 14, Dark, 0.6f);
	}

	void Railgun(Builder& b, const Frame& f, const float charge)
	{
		for (int k = -1; k <= 1; k += 2)	// brackets into the body, on either side as it may point back
			b.Box(f, V3(0, 0.12f, 0.3f * k - 0.15f), V3(0.24f, 0.025f, 0.04f), Dark, 0.4f);
		b.Box(f, V3(0, 0.2f, -0.62f), V3(0.12f, 0.14f, 0.32f), Steel, 0.5f);		// capacitors
		b.Tube(f, -0.16f, 0.2f, -0.85f, 0.05f, -0.2f, 0.05f, 10, Copper, 0.7f);
		b.Tube(f, 0.16f, 0.2f, -0.85f, 0.05f, -0.2f, 0.05f, 10, Copper, 0.7f);
		b.Box(f, V3(0, 0.3f, 0.45f), V3(0.055f, 0.03f, 1.f), Dark, 0.7f);			// the two rails
		b.Box(f, V3(0, 0.15f, 0.45f), V3(0.055f, 0.03f, 1.f), Dark, 0.7f);
		for (int i = 0; i < 6; ++i)
		{
			const float z = -0.15f + 0.27f * i;
			b.Box(f, V3(-0.075f, 0.225f, z), V3(0.02f, 0.125f, 0.045f), Steel, 0.5f);
			b.Box(f, V3(0.075f, 0.225f, z), V3(0.02f, 0.125f, 0.045f), Steel, 0.5f);
			const float lit = Clamp01(charge * 6.f - i);
			const V3 glow = Mix(V3(0.07f, 0.035f, 0.01f), V3(6.f, 3.2f, 0.9f), lit);
			b.Lamp(f.Point(0, 0.37f, z), 0.035f, glow);
			if (lit > 0.f) b.Lamp(f.Point(0, 0.225f, z), 0.05f, glow);
		}
	}

	// Where the exhausts are: the tailpipes of most cars sit low, half a metre from the middle.
	V3 Pipe(const Frame& car, const V3& size, const int side, const float behind) { return car.Point(0.45f * side, -size.y * 0.28f, -size.z - behind); }

	void Flame(Builder& b, const Frame& car, const V3& size, const float time)
	{
		for (int side = -1; side <= 1; side += 2)
		{
			const float length = 0.5f + 0.12f * sinf(time * 97.f + side) + 0.08f * sinf(time * 61.f);
			const V3 root = Pipe(car, size, side, 0.05f), tip = Pipe(car, size, side, 0.05f + length), belly = Mix(root, tip, 0.3f);
			const V3 hot(2.2f, 3.2f, 6.f), cool(0.15f, 0.5f, 3.2f);
			for (int i = 0; i < 10; ++i)
			{
				const float a = 2.f * Pi * i / 10, c = 2.f * Pi * (i + 1) / 10;
				const V3 p = car.x * (0.065f * cosf(a)) + car.y * (0.065f * sinf(a)), q = car.x * (0.065f * cosf(c)) + car.y * (0.065f * sinf(c));
				b.Vertex(root, hot); b.Vertex(belly + p, hot); b.Vertex(belly + q, hot);
				b.Vertex(belly + p, hot); b.Vertex(belly + q, hot); b.Vertex(tip, cool);
			}
		}
	}

	void Nitro(Builder& b, const Frame& car, const V3& size)
	{
		for (int side = -1; side <= 1; side += 2)
		{
			Frame f = car;	// the bottles stand behind the car, leaning forward
			f.z = Unit(car.y * 0.94f + car.z * 0.34f);
			f.y = Unit(Cross(f.z, car.x));
			f.at = car.Point(0.36f * side, 0.22f, -size.z - 0.06f);
			b.Tube(f, 0, 0, -0.3f, 0.07f, -0.26f, 0.105f, 14, Blue, 0.7f);
			b.Tube(f, 0, 0, -0.26f, 0.105f, 0.24f, 0.105f, 14, Blue, 0.8f, false);
			b.Tube(f, 0, 0, 0.24f, 0.105f, 0.32f, 0.04f, 14, Blue, 0.8f, false);
			b.Tube(f, 0, 0, 0.32f, 0.03f, 0.4f, 0.03f, 8, Brass, 0.8f);
			b.Tube(f, 0, 0, 0.02f, 0.108f, 0.12f, 0.108f, 14, White, 0.4f, false);
			b.Tube(f, 0, 0, -0.17f, 0.113f, -0.13f, 0.113f, 14, Steel, 0.7f, false);
			b.Tube(f, 0, 0, 0.17f, 0.113f, 0.2f, 0.113f, 14, Steel, 0.7f, false);
		}
		b.Box(car, V3(0, 0.02f, -size.z - 0.02f), V3(0.46f, 0.03f, 0.05f), Dark, 0.4f);
		b.Box(car, V3(0, 0.42f, -size.z), V3(0.46f, 0.02f, 0.04f), Dark, 0.4f);
	}

	// ---------------------------------------------------------------- effects

	Display::C_Texture2D g_Dot, g_Puff;	// a round glow, and a ragged cloud

	float Noise(const int x, const int y, const int wrap)
	{
		U32 n = (U32)((x % wrap) * 374761393 + (y % wrap) * 668265263);
		n = (n ^ (n >> 13)) * 1274126177u;
		return ((n ^ (n >> 16)) & 0xffff) / 65535.f;
	}
	float Clouds(const float x, const float y)
	{
		float sum = 0.f, weight = 0.5f;
		for (int cells = 4; cells <= 32; cells *= 2, weight *= 0.55f)
		{
			const float u = x * cells, v = y * cells;
			const int i = (int)u, j = (int)v;
			float a = u - i, b = v - j;
			a = a * a * (3 - 2 * a); b = b * b * (3 - 2 * b);
			sum += weight * ((Noise(i, j, cells) * (1 - a) + Noise(i + 1, j, cells) * a) * (1 - b) + (Noise(i, j + 1, cells) * (1 - a) + Noise(i + 1, j + 1, cells) * a) * b);
		}
		return sum;
	}
	bool Textures()
	{
		if (g_Puff.IsCreated())
			return true;
		const int Size = 128;
		for (int t = 0; t < 2; ++t)
		{
			Display::C_Texture2D& texture = t ? g_Puff : g_Dot;
			if (!Display::Device()->CreateTexture2D(Size, Size, 1, 0, Display::E_Format_A8R8G8B8, &texture))
				return false;
			Display::C_LockedRect rect = texture.LockRect2D(0);
			if (!rect.GetBits())
				return false;
			for (int y = 0; y < Size; ++y)
				for (int x = 0; x < Size; ++x)
				{
					const float u = (x + 0.5f) / Size, v = (y + 0.5f) / Size;
					const float edge = Clamp01(1.f - 2.f * sqrtf((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)));
					const float cloud = Clouds(u, v);
					const float alpha = t ? Clamp01((cloud * 1.5f + edge * 1.3f - 1.05f) * 1.7f) * Clamp01(edge * 4.f) : edge * edge;
					const U32 grey = t ? (U32)(150 + 105 * Clamp01(cloud * 1.1f)) : 255;
					((U32*)((U8*)rect.GetBits() + y * rect.GetPitch()))[x] = ((U32)(alpha * 255.f) << 24) | grey << 16 | grey << 8 | grey;
				}
			texture.UnlockRect2D(0);
		}
		return true;
	}

	struct Painter
	{
		std::vector<Sprite> out;
		V3 eye;

		void Quad(const V3& a, const V3& b, const V3& c, const V3& d, const V3& colour, const float alpha)
		{
			const V3 p[] = { a, b, c, a, c, d };
			const float uv[][2] = { {0,0},{1,0},{1,1},{0,0},{1,1},{0,1} };
			for (int i = 0; i < 6; ++i)
			{
				const Sprite s = { p[i].x, p[i].y, p[i].z, colour.x, colour.y, colour.z, alpha, uv[i][0], uv[i][1] };
				out.push_back(s);
			}
		}
		void Dot(const V3& at, const float size, const V3& colour, const float alpha, const float turn = 0.f)
		{
			const V3 toEye = eye - at;
			const float distance = Length(toEye);
			const V3 n = Unit(toEye), side = Unit(Cross(V3(0, 1, 0), n)), up = Cross(n, side);
			const V3 r = (side * cosf(turn) + up * sinf(turn)) * size, u = (up * cosf(turn) - side * sinf(turn)) * size;
			const V3 near_ = at + n * Maths::Min(size * 0.6f, distance * 0.3f);	// off the road it would cut
			Quad(near_ - r - u, near_ + r - u, near_ + r + u, near_ - r + u, colour, alpha);
		}
		void Line(const V3& a, const V3& b, const float width, const V3& colour, const float alpha)	// the glow's middle, stretched
		{
			const V3 side = Unit(Cross(b - a, eye - a)) * width;
			const V3 p[] = { a - side, a + side, b + side, a - side, b + side, b - side };
			const float u[] = { 0, 1, 1, 0, 1, 0 };
			for (int i = 0; i < 6; ++i)
			{
				const Sprite s = { p[i].x, p[i].y, p[i].z, colour.x, colour.y, colour.z, alpha, u[i], 0.5f };
				out.push_back(s);
			}
		}
		// electricity from a to b
		void Arc(const V3& a, const V3& b, const float width, const V3& colour, const float alpha, U32 seed, const float wild)
		{
			const V3 way = b - a, side = Unit(Cross(way, V3(0.3f, 1, 0.1f))), up = Unit(Cross(side, way));
			const int steps = 9;
			V3 last = a;
			for (int i = 1; i <= steps; ++i)
			{
				seed = seed * 1664525u + 1013904223u;
				const float x = ((seed >> 8 & 255) / 255.f - 0.5f) * wild, y = ((seed >> 16 & 255) / 255.f - 0.5f) * wild;
				const V3 next = i == steps ? b : a + way * ((float)i / steps) + side * x + up * y;
				Line(last, next, width * 3.5f, colour * 0.25f, alpha);
				Line(last, next, width, colour, alpha);
				last = next;
			}
		}
	};

	// A railgun's shot: a dead straight white-hot line in a golden glow, electricity crawling tightly
	// along it, and blue rings where it went through the air.
	void RailBeam(Painter& glow, const V3& gun, const V3& end, const float age, const float life, const U32 flicker)
	{
		const float left = 1.f - age / life, hot = expf(-age / 0.2f), warm = expf(-age / 0.6f);
		// opens from the muzzle in short steps; one long piece would start with a hard edge
		V3 from = gun;
		for (int k = 1; k <= 10; ++k)
		{
			const V3 to = k == 10 ? end : Mix(gun, end, Maths::Min(1.f, 0.6f * k / Length(end - gun)));
			const float open = 0.1f * k;
			glow.Line(from, to, 0.2f + 2.f * open, V3(1.5f, 0.6f, 0.1f), warm * 0.7f * open);
			glow.Line(from, to, 0.75f * (0.3f + 0.7f * warm) * (0.15f + 0.85f * open), V3(4.5f, 2.1f, 0.45f), warm * open);
			glow.Line(from, to, 0.27f * (0.25f + 0.75f * warm) * (0.15f + 0.85f * open), V3(9.f, 7.f, 4.f), Maths::Max(hot, 0.8f * left) * open);
			from = to;
		}

		const V3 way = Unit(end - gun), side = Unit(Cross(way, V3(0.02f, 1.f, 0.01f))), up = Cross(side, way);
		const float length = Length(end - gun);
		for (int strand = 0; strand < 3; ++strand)
		{
			U32 seed = (flicker / 2 + strand * 7919u) * 2654435761u + 12345u;
			V3 last = gun;
			for (float d = 0.f; d < length;)
			{
				d = Maths::Min(length, d + 0.7f + 0.035f * d);		// finer near the eye
				seed = seed * 1664525u + 1013904223u;
				const float turn = (seed >> 8 & 1023) / 1023.f * 2.f * Pi, out = (0.16f + 0.34f * ((seed >> 19 & 255) / 255.f)) * (1.f + 0.012f * d) * (1.f + 0.8f * (1.f - left));
				const V3 next = gun + way * d + side * (out * cosf(turn)) + up * (out * sinf(turn));
				const float thin = 0.024f + 0.001f * d;
				const float seen = left * Clamp01((Length(next - glow.eye) - 3.5f) / 5.f);	// not in the driver's face
				glow.Line(last, next, thin * 4.f, V3(1.4f, 0.6f, 0.15f), 0.7f * seen);
				glow.Line(last, next, thin, V3(5.f, 3.6f, 1.8f), seen);
				last = next;
			}
		}

		for (int ring = 0; ring < 16; ++ring)
		{
			const float d = 5.f + ring * (7.f + 0.8f * ring), old = age - d / 1500.f;
			if (d > length || old <= 0.f)
				continue;
			const float radius = 0.35f + (1.3f + 0.05f * ring) * (1.f - expf(-old * 5.f)), alpha = Clamp01(1.f - old / (0.8f * life));
			const V3 middle = gun + way * d;
			for (int s = 0; s < 32; ++s)
			{
				const float a = 2.f * Pi * s / 32, b = 2.f * Pi * (s + 1) / 32;
				const V3 p = middle + side * (radius * cosf(a)) + up * (radius * sinf(a)), q = middle + side * (radius * cosf(b)) + up * (radius * sinf(b));
				glow.Line(p, q, 0.1f + 0.004f * d, V3(0.35f, 0.6f, 2.4f), alpha * alpha);
				glow.Line(p, q, 0.025f + 0.001f * d, V3(1.2f, 1.6f, 3.5f), alpha);
			}
		}
		glow.Dot(gun, 0.7f + 1.6f * hot, V3(5.f, 2.8f, 0.9f), hot);
		glow.Dot(end, 1.2f + 2.6f * warm, V3(4.f, 2.2f, 0.8f), warm);
	}

	void Bind(const Display::E_BlendMode blend, const bool writeDepth)
	{
		Display::Device()->SetBlendMode(blend);
		Display::Device()->SetCullMode(Display::E_CullMode_None);
		Display::Device()->SetDepthEnable(Display::E_Bool_True);
		Display::Device()->SetDepthWriteEnable(writeDepth ? Display::E_Bool_True : Display::E_Bool_False);
	}
	template<class T> void Draw(const std::vector<T>& vertices, const Display::E_BasicRenderVertexShader kind)
	{
		const size_t batch = 6000;
		for (size_t first = 0; first < vertices.size(); first += batch)
		{
			const U32 count = (U32)Maths::Min(batch, vertices.size() - first);
			T* to = (T*)Display::Device()->BeginVertices(Display::E_PrimitiveType_TriangleList, count, sizeof(T), Display::BasicRender()->m_pVertexDeclaration[kind], true);
			if (!to)
				return;
			memcpy(to, &vertices[first], count * sizeof(T));
			Display::Device()->EndVertices(to + count);
		}
	}
	Frame Pose(Actors::C_VehicleActor* car)
	{
		return Body(car, car->Blur2PCRenderMatrix());
	}
	Frame Between(const Frame& a, const Frame& b, const float t)
	{
		Frame f = b;
		if (Length(b.at - a.at) < 20.f)
		{
			f.at = Mix(a.at, b.at, t);
			f.z = Unit(Mix(a.z, b.z, t));
			f.x = Unit(Cross(Mix(a.y, b.y, t), f.z));
			f.y = Cross(f.z, f.x);
		}
		return f;
	}
}

void C_FreedomMod::RenderSolid(const Light& light)
{
	if (!Active() || m_Cars.empty())
		return;
	C_RaceLogicLayer* layer = C_GameApp::GetInstance()->GetRaceBookLayer()->GetRaceLogicLayer();
	if (!layer || layer->GetNumVehicles() != (int)m_Cars.size())
		return;
	m_Eye = V3(light.eye);
	memcpy(m_ToClip, light.toClip, sizeof(m_ToClip));
	m_EyeRight = Unit(V3(m_ToClip[0], m_ToClip[4], m_ToClip[8]));
	static Builder b;
	b.out.clear();
	b.eye = V3(light.eye); b.toSun = Unit(V3(light.toSun));
	b.sun = V3(light.sun[0], light.sun[1], light.sun[2]); b.sky = V3(light.sky[0], light.sky[1], light.sky[2]);
	const float between = WorldRender::Blur2PCInterpRenderAlpha();

	for (const auto& item : m_Tracked)
	{
		const Tracked& t = item.second;
		const Frame f = Between(t.before, t.now, between);
		if (Length(f.at - b.eye) > DrawDistance)
			continue;
		Missile(b, f, Clamp01((t.age - 0.08f) / 0.12f));
	}

	for (int i = 0; i < (int)m_Cars.size(); ++i)
	{
		Actors::C_VehicleLogicActor* logic = layer->GetLogicVehicleActor(i);
		Actors::C_VehicleActor* car = logic->GetGraphicalActor(i);
		if (!car || logic->IsWreckedOrEliminated())
			continue;
		const Frame f = Pose(car);
		if (Length(f.at - b.eye) > DrawDistance * 0.6f)
			continue;
		const V3 size(car->GetExtents());

		const Gun* gun = NULL;
		const Rail* rail = NULL;
		for (const Gun& g : m_Guns) if (g.vehicle == i) gun = &g;
		for (const Rail& r : m_Rails) if (r.vehicle == i) rail = &r;
		// the weapon in use, else the one that is ready
		const VehiclePickupInfo& store = logic->GetPickupInfo();
		bool nitro = m_Cars[i].nitro > 0.f;
		for (int p = 0; p < store.mPickupStore.Size(); ++p)
			nitro = nitro || store.mPickupStore[p].mType == E_PICKUP_TYPE_NITROUS;
		const E_PICKUP_TYPE ready = store.mPickupStoreIndex >= 0 && store.mPickupStoreIndex < store.mPickupStore.Size() ? store.mPickupStore[store.mPickupStoreIndex].mType : E_PICKUP_TYPE_NONE;
		if (gun)
			Minigun(b, Mount(f, size, 1.f, gun->backwards), m_Time * 38.f, Clamp01(gun->rounds / 45.f));
		else if (rail)
			Railgun(b, RailMount(f, size, rail->backwards), rail->fired ? 0.f : 1.f - rail->charge / RailCharge());
		else if (ready == E_PICKUP_TYPE_BLINDFIRE)
			Minigun(b, Mount(f, size, 1.f, false), 0.f, 0.f);
		else if (ready == E_PICKUP_TYPE_BOMB)
			Railgun(b, RailMount(f, size, false), 0.f);
		// the missile waits in the boot; on a truck it lies on the bed
		const CarState& state = m_Cars[i];
		const float out = state.openBefore + (state.open - state.openBefore) * between;
		if (out > (car->Blur2PCHasBoot() ? 0.25f : 0.f) || (ready == E_PICKUP_TYPE_SHUNT && !car->Blur2PCHasBoot()))
		{
			const Frame cradle = Cradle(i, f, size, out);
			const float back = Dot(cradle.at - f.at, f.z);
			Launcher(b, cradle, f.Point(0.f, Deck(i) - 0.2f, back));
		}
		if (nitro)
			Nitro(b, f, size);
		if (m_Cars[i].nitro > 0.f)
			Flame(b, f, size, m_Time);
	}
	if (b.out.empty())
		return;
	Display::Device()->InvalidateState();
	Display::BasicRender()->BindColoured3D();
	Bind(Display::E_BlendMode_Solid, true);
	Display::C_StencilState sharp;	// like the cars (m_NoMotionBlurStates): kept out of the motion blur
	sharp.m_StencilEnable = Display::E_Bool_True;
	sharp.m_StencilFunc = Display::E_CmpFunc_Always;
	sharp.m_StencilRef = 0xFF;
	sharp.m_StencilMask = 0x00;
	sharp.m_StencilWriteMask = 0xFF;
	sharp.m_StencilFail = sharp.m_StencilDepthFail = Display::E_StencilOp_Keep;
	sharp.m_StencilDepthPass = Display::E_StencilOp_Replace;
	Display::Device()->SetStencilState(sharp);
	Draw(b.out, Display::E_BasicRenderVertexShader_Coloured3D);
	Display::Device()->InvalidateState();
	Display::Device()->DefaultStates();
}

void C_FreedomMod::RenderLock()
{
	if (!Active() || m_LockTarget < 0 || m_LockTarget >= (int)m_Cars.size())
		return;
	C_RaceLogicLayer* layer = C_GameApp::GetInstance()->GetRaceBookLayer()->GetRaceLogicLayer();
	Actors::C_VehicleActor* car = layer && layer->GetNumVehicles() == (int)m_Cars.size() ? layer->GetLogicVehicleActor(m_LockTarget)->GetGraphicalActor(m_LockTarget) : NULL;
	if (!car)
		return;
	const Display::C_Viewport viewport = Display::Device()->GetViewport();
	const float width = (float)viewport.GetW(), height = (float)viewport.GetH();
	const auto project = [&](const V3& p, float& x, float& y)	// to pixels from the middle
	{
		const float* m = m_ToClip;
		const float w = p.x * m[3] + p.y * m[7] + p.z * m[11] + m[15];
		if (w < 0.5f)
			return false;
		x = (p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12]) / w * 0.5f * width;
		y = (p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13]) / w * 0.5f * height;
		return true;
	};
	const V3 size(car->GetExtents()), at = Pose(car).at;
	float x, y, sideX, sideY;
	if (!project(at, x, y) || !project(at + m_EyeRight * (1.15f * Maths::Max(size.x, size.y)), sideX, sideY))
		return;

	const float unit = height / 720.f;
	const float lock = m_Lock >= 1.f ? 1.f : Clamp01(m_Lock - (1.f - WorldRender::Blur2PCInterpRenderAlpha()) * m_LockStep), open = powf(1.f - lock, 1.4f);
	const bool locked = lock >= 1.f;
	const float tight = Maths::Max(sideX - x, 15.f * unit), half = tight * (1.f + 1.5f * open) + 95.f * unit * open;
	x = Maths::Clamp(x, half - width * 0.5f, width * 0.5f - half);
	y = Maths::Clamp(y, half - height * 0.5f, height * 0.5f - half);

	static std::vector<Solid> out;
	out.clear();
	const auto bar = [&](float x0, float y0, float x1, float y1, const float thick, const V3& c, const float alpha)
	{
		const float dx = x1 - x0, dy = y1 - y0, length = Maths::Max(sqrtf(dx * dx + dy * dy), 0.001f), ax = dx / length * thick, ay = dy / length * thick;
		x0 -= ax; y0 -= ay; x1 += ax; y1 += ay;		// square ends that meet at the corners
		const float px[] = { x0 - ay, x0 + ay, x1 + ay, x1 - ay }, py[] = { y0 + ax, y0 - ax, y1 - ax, y1 + ax };
		const int order[] = { 0, 1, 2, 0, 2, 3 };
		for (int i = 0; i < 6; ++i)
		{
			const Solid s = { px[order[i]] * 2.f / width, py[order[i]] * 2.f / height, 0.5f, c.x, c.y, c.z, alpha };
			out.push_back(s);
		}
	};
	const auto write = [&](const char* text, float left, const float base, const float tall, const float thick, const V3& c, const float alpha)
	{
		// strokes on a grid of 2 by 4: from, to, from, to
		static const struct { char letter; const char* strokes; } font[] = { {'0',"0004042424200020"},{'1',"10141403"},{'2',"04242422220202000020"},{'3',"0424242022020020"},{'4',"040202222420"},{'5',"2404040202222220 2000"},{'6',"2404040000202022 2202"},{'7',"04242410"},{'8',"00040424242020000222"},{'9',"0222042404022420"},
			{'C',"240404000020"},{'D',"0004041414232321 21101000"},{'E',"240404000020 0212"},{'G',"24040400002020222212"},{'I',"1014"},{'K',"000402240220"},{'L',"04000020"},{'M',"00040412122424 20"},{'N',"000404202024"},{'O',"0004042424202000"} };
		for (; *text; ++text, left += tall * 0.72f)
			for (const auto& f : font)
				if (f.letter == *text)
				{
					int n[4], have = 0;
					for (const char* p = f.strokes; *p; ++p)
						if (*p != ' ')
						{
							n[have++] = *p - '0';
							if (have == 4)
							{
								bar(left + n[0] * tall * 0.25f, base + n[1] * tall * 0.25f, left + n[2] * tall * 0.25f, base + n[3] * tall * 0.25f, thick, c, alpha);
								have = 0;
							}
						}
				}
	};
	const V3 white(0.75f, 0.92f, 1.f), red(1.f, 0.2f, 0.06f);
	const V3 colour = locked ? red : white;
	char range[16];
	sprintf(range, "%dM", (int)Length(at - m_Eye));
	const float shown = locked && m_LockAge < 0.6f && fmodf(m_LockAge * 9.f, 1.f) > 0.6f ? 0.35f : 1.f;	// flashes as it catches
	for (int pass = 0; pass < 2; ++pass)	// a dark edge first, to read against the sky
	{
		const float thick = (locked ? 1.6f : 1.1f) * unit + (pass ? 0.f : 1.1f * unit), alpha = pass ? shown : 0.45f * shown;
		const V3 c = pass ? colour : V3();
		const float arm = locked ? half : half * (0.35f + 0.25f * lock);	// corners that grow into a square
		for (int sx = -1; sx <= 1; sx += 2)
			for (int sy = -1; sy <= 1; sy += 2)
			{
				bar(x + sx * half, y + sy * half, x + sx * (half - arm), y + sy * half, thick, c, alpha);
				bar(x + sx * half, y + sy * half, x + sx * half, y + sy * (half - arm), thick, c, alpha);
			}
		const float tall = 13.f * unit, base = y - half - 21.f * unit, stroke = 0.7f * unit + (pass ? 0.f : 1.f * unit);
		write(locked ? "LOCKED" : "LOCKING", x - (locked ? 6 : 7) * tall * 0.36f, base, tall, stroke, c, alpha);
		write(range, x + half + 7.f * unit, y - 0.5f * tall, tall, stroke, c, alpha);
		if (locked)		// a diamond inside
			for (int k = 0; k < 4; ++k)
			{
				const float d = half * 0.42f, a = k * Pi * 0.5f, e = a + Pi * 0.5f;
				bar(x + d * cosf(a), y + d * sinf(a), x + d * cosf(e), y + d * sinf(e), thick * 0.7f, c, alpha);
			}
		else			// the seat it closes on
			for (int k = 0; k < 4; ++k)
			{
				const float a = k * Pi * 0.5f, from = half + 3.f * unit, to = half + (6.f + 12.f * open) * unit;
				bar(x + from * cosf(a), y + from * sinf(a), x + to * cosf(a), y + to * sinf(a), thick, c, alpha);
			}
	}
	static const float identity[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
	Display::Device()->InvalidateState();
	Display::Device()->DefaultStates();
	Display::BasicRender()->BindColoured3D();
	Display::Device()->SetVertexShaderConstantF(CV_DISPLAY_VIEWPROJ_MATRIX, identity, 4);	// already projected
	Display::Device()->SetBlendMode(Display::E_BlendMode_Alpha);
	Display::Device()->SetCullMode(Display::E_CullMode_None);
	Display::Device()->SetDepthEnable(Display::E_Bool_False);
	Draw(out, Display::E_BasicRenderVertexShader_Coloured3D);
	Display::Device()->SetVertexShaderConstantF(CV_DISPLAY_VIEWPROJ_MATRIX, (const F32*)&Display::Device()->GetView()->GetViewSettings3D().GetViewProjMatrix(), 4);
	Display::Device()->InvalidateState();
	Display::Device()->DefaultStates();
}

void C_FreedomMod::RenderEffects(const Maths::HVec3& eye)
{
	if (!Active() || m_Cars.empty())
		return;
	C_RaceLogicLayer* layer = C_GameApp::GetInstance()->GetRaceBookLayer()->GetRaceLogicLayer();
	if (!layer || layer->GetNumVehicles() != (int)m_Cars.size() || !Textures())
		return;
	static Painter smoke, glow;
	smoke.out.clear(); glow.out.clear();
	smoke.eye = glow.eye = V3(eye);
	const float back = (1.f - WorldRender::Blur2PCInterpRenderAlpha()) / 60.f;
	const U32 flicker = (U32)(m_Time * 25.f);

	static std::vector<std::pair<float, const Particle*> > order;	// smoke from far to near
	order.clear();
	for (const Particle& p : m_Particles)
	{
		const float distance = Length(p.at - glow.eye);
		if (distance > DrawDistance * 1.5f)
			continue;
		if (!p.glow) { order.push_back(std::make_pair(-distance, &p)); continue; }
		const float t = p.age / p.life, size = p.from + (p.to - p.from) * t;
		const V3 at = p.at - p.speed * back;
		if (p.rise < 0.f)	// a spark draws a streak
			glow.Line(at, at - p.speed * 0.03f, size, p.colour, p.alpha * (1.f - t));
		else
			glow.Dot(at, size, p.colour, p.alpha * (1.f - t));
	}
	std::sort(order.begin(), order.end());
	for (const auto& o : order)
	{
		const Particle& p = *o.second;
		const float t = p.age / p.life, size = p.from + (p.to - p.from) * sqrtf(t);
		smoke.Dot(p.at - p.speed * back, size, p.colour, p.alpha * (1.f - t) * Clamp01(t * 12.f + 0.3f), p.life * 40.f + t * 0.6f);
	}

	for (size_t i = 0; i < m_Beams.size(); ++i)
	{
		const Beam& beam = m_Beams[i];
		if (beam.rail)
		{
			RailBeam(glow, beam.from, beam.to, beam.age, beam.life, flicker);
			continue;
		}
		const float left = 1.f - beam.age / beam.life, length = Length(beam.to - beam.from);
		if (!beam.coil)
		{
			glow.Line(beam.from, beam.to, beam.width * (0.4f + 0.6f * left), beam.colour, left);
			continue;
		}
		glow.Line(beam.from, beam.to, beam.width, beam.colour * 0.5f, left * left);
		const int pieces = Maths::Clamp((int)(length / 6.f), 1, 40);
		for (int s = 0; s < pieces; ++s)
			for (int strand = 0; strand < 2; ++strand)
				glow.Arc(Mix(beam.from, beam.to, (float)s / pieces), Mix(beam.from, beam.to, (float)(s + 1) / pieces), 0.022f, beam.colour * 1.6f, left, flicker * 77u + s * 131u + strand * 977u + (U32)i, Maths::Min(0.8f, length * 0.12f));
	}

	for (const Ring& ring : m_Rings)
	{
		const float t = ring.age / ring.life, grown = 1.f - (1.f - t) * (1.f - t), radius = ring.radius * grown, left = 1.f - t;
		const int sides = 48;
		for (int s = 0; s < sides; ++s)
		{
			const float a0 = 2.f * Pi * s / sides, a1 = 2.f * Pi * (s + 1) / sides;
			const V3 d0(cosf(a0), 0, sinf(a0)), d1(cosf(a1), 0, sinf(a1)), up(0, 0.25f, 0);
			glow.Line(ring.at + d0 * radius + up, ring.at + d1 * radius + up, 0.3f + radius * 0.03f, ring.colour, left * left);
			if (ring.vehicle >= 0)	// EMP: a dome of it, and arcs along the ground
			{
				for (int level = 1; level < 4; ++level)
				{
					const float h = level * Pi / 8.f, r = radius * cosf(h);
					const V3 lift(0, radius * sinf(h) * 0.6f, 0);
					glow.Line(ring.at + d0 * r + lift, ring.at + d1 * r + lift, radius * 0.08f, ring.colour * 0.14f, left);
				}
				if (s % 4 == 0)
					glow.Arc(ring.at + d0 * (radius * 0.35f) + up, ring.at + d0 * radius + up, 0.035f, V3(0.9f, 1.8f, 4.f), left, flicker * 31u + s * 7u, radius * 0.22f);
			}
		}
	}

	for (int i = 0; i < (int)m_Cars.size(); ++i)
	{
		Actors::C_VehicleLogicActor* logic = layer->GetLogicVehicleActor(i);
		Actors::C_VehicleActor* car = logic->GetGraphicalActor(i);
		if (!car || logic->IsWreckedOrEliminated())
			continue;
		const Frame f = Pose(car);
		if (Length(f.at - glow.eye) > DrawDistance)
			continue;
		const V3 size(car->GetExtents());
		if (m_Cars[i].nitro > 0.f)	// flames from the two pipes
			for (int side = -1; side <= 1; side += 2)
				for (int k = 0; k < 7; ++k)
				{
					const float shake = 0.8f + 0.2f * sinf(m_Time * 97.f + k * 2.f + side), way = k / 6.f;
					const V3 at = Pipe(f, size, side, 0.1f + way * 0.9f * shake);
					glow.Dot(at, (0.24f - 0.12f * way) * shake, Mix(V3(1.1f, 1.7f, 4.5f), V3(2.6f, 0.9f, 0.25f), way), 0.9f - 0.5f * way);
				}
		for (const Rail& rail : m_Rails)
			if (rail.vehicle == i && !rail.fired)
			{
				const Frame m = RailMount(f, size, rail.backwards);
				const float charge = 1.f - rail.charge / RailCharge();
				glow.Dot(RailMuzzle(m), 0.1f + 0.35f * charge, V3(3.6f, 1.9f, 0.5f), charge);
				for (int k = 0; k < 3; ++k)
					glow.Arc(m.Point(0, 0.16f, 0.4f * k), m.Point(0, 0.3f, 0.4f * k + 0.45f), 0.012f, V3(4.5f, 2.6f, 0.9f), charge, flicker * 13u + k, 0.25f);
			}
		if (logic->mShieldTime > 0.f)	// EMP shield: a field that shows at its edge, with arcs running over it
		{
			const V3 half(size.x * 1.45f, size.y * 1.75f, size.z * 1.22f);
			const auto shell = [&](const float a, const float h) { return f.Point(half.x * cosf(h) * cosf(a), half.y * sinf(h), half.z * cosf(h) * sinf(a)); };
			const auto rim = [&](const V3& p) { const float facing = fabsf(::Game::Dot(Unit(p - f.at), Unit(glow.eye - p))); return 0.05f + 0.4f * powf(1.f - facing, 3.f); };
			const int sides = 24, levels = 8;
			for (int s = 0; s < sides; ++s)
				for (int l = 0; l < levels; ++l)
				{
					const float a0 = 2.f * Pi * s / sides, a1 = 2.f * Pi * (s + 1) / sides, h0 = Pi * (-0.15f + 0.65f * l / levels), h1 = Pi * (-0.15f + 0.65f * (l + 1) / levels);
					const V3 p[] = { shell(a0, h0), shell(a1, h0), shell(a1, h1), shell(a0, h0), shell(a1, h1), shell(a0, h1) };
					for (int v = 0; v < 6; ++v)
					{
						const Sprite q = { p[v].x, p[v].y, p[v].z, 0.25f, 0.6f, 1.5f, rim(p[v]), 0.5f, 0.5f };
						glow.out.push_back(q);
					}
				}
			for (int k = 0; k < 7; ++k)
			{
				const U32 n = (flicker / 3 + k * 5) * 2654435761u;
				const float a = 2.f * Pi * (n >> 8 & 255) / 255.f, h = 0.1f + 1.1f * (n >> 16 & 255) / 255.f;
				glow.Arc(shell(a, h), shell(a + 0.8f, h * 0.5f), 0.018f, V3(0.7f, 1.6f, 4.f), 0.85f, flicker * 17u + k, 0.35f);
			}
		}
	}

	// The alpha pass often draws into a smaller target that is laid over the picture later as
	// colour + picture * alpha, so alpha here is what still shows through.
	if (smoke.out.empty() && glow.out.empty())
		return;
	Display::Device()->InvalidateState();
	Display::Device()->DefaultStates();
	if (!smoke.out.empty())
	{
		Display::BasicRender()->BindTextured3D(&g_Puff, Display::E_TextureAddress_Clamp);
		Bind(Display::E_BlendMode_Alpha, false);
		Display::Device()->SetBlend(Display::E_Blend_SrcAlpha, Display::E_Blend_InvSrcAlpha, Display::E_BlendOp_Add, Display::E_Blend_Zero, Display::E_Blend_InvSrcAlpha, Display::E_BlendOp_Add);
		Draw(smoke.out, Display::E_BasicRenderVertexShader_Textured3D);
	}
	Display::BasicRender()->BindTextured3D(&g_Dot, Display::E_TextureAddress_Clamp);
	Bind(Display::E_BlendMode_AlphaAdditive, false);
	Display::Device()->SetBlend(Display::E_Blend_SrcAlpha, Display::E_Blend_One, Display::E_BlendOp_Add, Display::E_Blend_Zero, Display::E_Blend_One, Display::E_BlendOp_Add);
	Draw(glow.out, Display::E_BasicRenderVertexShader_Textured3D);
	Display::Device()->InvalidateState();
	Display::Device()->DefaultStates();
}

} // namespace Game
