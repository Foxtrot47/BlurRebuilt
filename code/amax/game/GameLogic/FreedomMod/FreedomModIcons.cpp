#include "stdafx.h"

// [Blur2PC] See FreedomMod.h: the weapons' icons. The game keeps its icons in strips of glass tiles
// with a sign on each (perk_sheet and its like in the user interface's bundles). When one is
// loaded, the empty tile is found by comparing the rows, and our signs, drawn here from
// simple shapes, are put on it. The same strip serves the pickups on the track.
#include <GameLogic/FreedomMod/FreedomModIcons.h>
#include <vector>
#include <cmath>
#include <algorithm>

namespace Display { namespace ResourceBundler { extern bool (*g_Blur2PCPicture)(const char* name, U32 width, U32 height, const U8* blocks, bool alpha, std::vector<U32>& picture); } }	// ResourceBundleSingle.cpp

namespace Game
{
namespace FreedomModIcons
{

namespace
{
	const int W = 128, H = 96;	// of a row of the strips
	struct P { float x, y; };
	typedef std::vector<P> Shape;

	// ---- drawing: how much of each pixel a sign covers, from 4 by 4 samples. Origin in the tile's middle, y down.
	struct Sign
	{
		std::vector<unsigned char> dots;	// samples
		Sign() : dots(W * 4 * H * 4, 0) {}
		template<class Inside> void Fill(const Inside& inside, const bool take = false)
		{
			for (int y = 0; y < H * 4; ++y)
				for (int x = 0; x < W * 4; ++x)
					if (inside((x + 0.5f) / 4.f - 64.f, (y + 0.5f) / 4.f - 48.f))
						dots[y * W * 4 + x] = take ? 0 : 1;
		}
		void Disc(const float cx, const float cy, const float r, const bool take = false) { Fill([=](const float x, const float y) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r; }, take); }
		void Bar(const P a, const P b, const float r, const bool take = false)	// with round ends
		{
			Fill([=](const float x, const float y)
			{
				const float dx = b.x - a.x, dy = b.y - a.y, t = std::min(1.f, std::max(0.f, ((x - a.x) * dx + (y - a.y) * dy) / std::max(dx * dx + dy * dy, 1e-6f)));
				const float ex = x - a.x - dx * t, ey = y - a.y - dy * t;
				return ex * ex + ey * ey < r * r;
			}, take);
		}
		void Area(const Shape& s, const bool take = false)
		{
			Fill([&](const float x, const float y)
			{
				bool in = false;
				for (size_t i = 0, j = s.size() - 1; i < s.size(); j = i++)
					if ((s[i].y > y) != (s[j].y > y) && x < (s[j].x - s[i].x) * (y - s[i].y) / (s[j].y - s[i].y) + s[i].x)
						in = !in;
				return in;
			}, take);
		}
		void Arc(const float r, const float half, const float middle, const float span)	// a piece of a ring, angles in degrees
		{
			Fill([=](const float x, const float y)
			{
				float a = atan2f(y, x) * 57.29578f - middle;
				a = a > 180.f ? a - 360.f : a < -180.f ? a + 360.f : a;
				return fabsf(sqrtf(x * x + y * y) - r) < half && fabsf(a) < span;
			});
		}
		float Cover(const int x, const int y) const
		{
			if (x < 0 || y < 0 || x >= W || y >= H)
				return 0.f;
			int sum = 0;
			for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) sum += dots[(y * 4 + j) * W * 4 + x * 4 + i];
			return sum / 16.f;
		}
		float Small(const float dx, const float dy, const float scale) const	// of a pixel this far from the middle of the sign, drawn smaller
		{
			int sum = 0;
			for (int j = 0; j < 4; ++j)
				for (int i = 0; i < 4; ++i)
				{
					const int x = (int)((64.f + (dx + i / 4.f) / scale) * 4.f), y = (int)((48.f + (dy + j / 4.f) / scale) * 4.f);
					sum += x >= 0 && y >= 0 && x < W * 4 && y < H * 4 ? dots[y * W * 4 + x] : 0;
				}
			return sum / 16.f;
		}
	};
	Shape Round(Shape s)	// cuts the corners three times
	{
		for (int n = 0; n < 3; ++n)
		{
			Shape out;
			for (size_t i = 0; i < s.size(); ++i)
			{
				const P a = s[i], b = s[(i + 1) % s.size()];
				out.push_back(P{ a.x * 0.75f + b.x * 0.25f, a.y * 0.75f + b.y * 0.25f });
				out.push_back(P{ a.x * 0.25f + b.x * 0.75f, a.y * 0.25f + b.y * 0.75f });
			}
			s = out;
		}
		return s;
	}
	Shape Mirrored(Shape half)	// the other side of the line x = 0
	{
		for (size_t i = half.size(); i-- > 0;)
			if (half[i].x != 0.f) half.push_back(P{ -half[i].x, half[i].y });
		return half;
	}
	const Shape Flash = { { 5.f, -13.f }, { -6.5f, 2.f }, { -0.5f, 2.f }, { -5.f, 13.f }, { 6.5f, -3.f }, { 0.5f, -3.f } };

	Sign Draw(const E_Icon icon)
	{
		Sign s;
		switch (icon)
		{
		case Icon_Missile:		// on its way up to the right
		{
			const auto at = [](const float along, const float aside) { const float c = 0.7071f; return P{ (along + aside) * c, (-along + aside) * c }; };
			s.Bar(at(-13, 0), at(13, 0), 4.6f);
			s.Area({ at(12, -4.6f), at(27, 0), at(12, 4.6f) });
			s.Area({ at(-7, -4), at(-16, -13), at(-21, -13), at(-17, -3) });
			s.Area({ at(-7, 4), at(-16, 13), at(-21, 13), at(-17, 3) });
			s.Area({ at(9, -4), at(3, -9), at(0, -9), at(2, -4) });
			s.Area({ at(9, 4), at(3, 9), at(0, 9), at(2, 4) });
			s.Bar(at(7.5f, -6), at(7.5f, 6), 1.1f, true);
			s.Bar(at(-22.5f, 0), at(-29, 0), 1.8f);
			s.Bar(at(-22, -5), at(-26, -5), 1.4f);
			s.Bar(at(-22, 5), at(-26, 5), 1.4f);
			break;
		}
		case Icon_Railgun:		// two rails from the breech, and the shot between them
			s.Area({ { -33, -9 }, { -10, -12 }, { -6, -9 }, { -6, 9 }, { -10, 12 }, { -33, 9 } });
			s.Area({ { -8, -10 }, { 27, -10 }, { 30, -7 }, { 30, -5 }, { -8, -5 } });
			s.Area({ { -8, 10 }, { 27, 10 }, { 30, 7 }, { 30, 5 }, { -8, 5 } });
			s.Bar({ -1, 0 }, { 24, 0 }, 1.6f);
			s.Area({ { 22, -4.5f }, { 37, 0 }, { 22, 4.5f } });
			for (int i = 0; i < 3; ++i)
				s.Bar({ -27.f + 6 * i, -5 }, { -27.f + 6 * i, 5 }, 1.2f, true);
			s.Area({ { -27, 9 }, { -14, 9 }, { -9, 19 }, { -32, 19 } });
			break;
		case Icon_Airstrike:	// an A-10 from above
		{
			s.Bar({ 0, -18 }, { 0, 16 }, 3.1f);
			s.Bar({ 0, -24 }, { 0, -18 }, 1.3f);
			s.Area(Mirrored({ { 0, -7 }, { 9, -7 }, { 32, -4 }, { 32, 2 }, { 9, 4 }, { 0, 4 } }));
			for (const float x : { -7.f, 7.f })
			{
				s.Bar({ x, 7 }, { x, 13 }, 3.3f);
				s.Bar({ 0, 9 }, { x, 9 }, 1.6f);
			}
			s.Area(Mirrored({ { 0, 16 }, { 13, 16.5f }, { 13, 21 }, { 0, 21 } }));
			s.Bar({ -13, 14 }, { -13, 22 }, 1.5f);
			s.Bar({ 13, 14 }, { 13, 22 }, 1.5f);
			break;
		}
		case Icon_Emp:			// waves from a flash
			s.Area(Flash);
			for (const float side : { 0.f, 180.f })
			{
				s.Arc(17.f, 2.2f, side, 48.f);
				s.Arc(26.f, 2.2f, side, 44.f);
			}
			break;
		case Icon_Minigun:		// its six barrels from the front
			s.Disc(0, 0, 23.f);
			s.Disc(0, 0, 19.5f, true);
			for (int i = 0; i < 6; ++i)
			{
				const float a = (i + 0.5f) * 1.0471976f, x = 11.8f * cosf(a), y = 11.8f * sinf(a);
				s.Disc(x, y, 5.4f);
				s.Disc(x, y, 2.3f, true);
			}
			s.Disc(0, 0, 3.4f);
			break;
		case Icon_Nitro:		// a flame
			s.Area(Round({ { 2, -28 }, { 6, -15 }, { 15, -4 }, { 18, 10 }, { 13, 21 }, { 0, 25 }, { -13, 21 }, { -18, 9 }, { -14, -3 }, { -9, -9 }, { -7, -2 }, { -3, -10 } }));
			s.Area(Round({ { 1, -4 }, { 7, 5 }, { 9, 13 }, { 5, 20 }, { 0, 21 }, { -5, 20 }, { -9, 13 }, { -6, 7 }, { -3, 9 } }), true);
			s.Area(Round({ { 0, 5 }, { 4, 12 }, { 3, 17 }, { 0, 18 }, { -3, 17 }, { -4, 12 } }));
			break;
		case Icon_Shield:		// with the flash of the EMP
		{
			const auto crest = [](const float k) { return Mirrored({ { 0, -24 * k }, { 9 * k, -19 * k }, { 20 * k, -18 * k }, { 20 * k, 0 }, { 14 * k, 13 * k }, { 0, 24 * k } }); };
			s.Area(crest(1.f));
			s.Area(crest(0.8f), true);
			s.Area(Flash);
			break;
		}
		default:
			break;
		}
		return s;
	}
	const Sign& Of(const E_Icon icon)
	{
		static Sign* signs[Icon_Count];
		if (!signs[icon])
			signs[icon] = new Sign(Draw(icon));
		return *signs[icon];
	}

	// ---- the game's pictures: 4 by 4 blocks of two colours and what is between them (DXT1), with alpha before each (DXT5)
	void Unpack(const U8* blocks, const bool alpha, const U32 width, const U32 height, std::vector<U32>& out)
	{
		out.assign(width * height, 0xff000000);
		for (U32 by = 0; by < height; by += 4)
			for (U32 bx = 0; bx < width; bx += 4)
			{
				int a[8] = { 255 };
				unsigned long long which = 0;
				if (alpha)
				{
					a[0] = blocks[0]; a[1] = blocks[1];
					for (int i = 1; i < 7; ++i)
						a[i + 1] = a[0] > a[1] ? ((7 - i) * a[0] + i * a[1]) / 7 : i < 5 ? ((5 - i) * a[0] + i * a[1]) / 5 : i == 5 ? 0 : 255;
					for (int i = 0; i < 6; ++i)
						which |= (unsigned long long)blocks[2 + i] << (8 * i);
					blocks += 8;
				}
				const int c0 = blocks[0] | blocks[1] << 8, c1 = blocks[2] | blocks[3] << 8;
				int c[4][3] = { { (c0 >> 11) * 255 / 31, (c0 >> 5 & 63) * 255 / 63, (c0 & 31) * 255 / 31 }, { (c1 >> 11) * 255 / 31, (c1 >> 5 & 63) * 255 / 63, (c1 & 31) * 255 / 31 } };
				for (int k = 0; k < 3; ++k)
				{
					c[2][k] = c0 > c1 || alpha ? (2 * c[0][k] + c[1][k]) / 3 : (c[0][k] + c[1][k]) / 2;
					c[3][k] = c0 > c1 || alpha ? (c[0][k] + 2 * c[1][k]) / 3 : 0;
				}
				const U32 bits = blocks[4] | blocks[5] << 8 | blocks[6] << 16 | (U32)blocks[7] << 24;
				blocks += 8;
				for (int i = 0; i < 16; ++i)
				{
					const U32 x = bx + (i & 3), y = by + (i >> 2);
					const int* p = c[bits >> (2 * i) & 3];
					if (x < width && y < height)
						out[y * width + x] = (U32)(alpha ? a[which >> (3 * i) & 7] : 255) << 24 | p[0] << 16 | p[1] << 8 | p[2];
				}
			}
	}

	std::vector<U32> g_Strip;

	// The fans' demands: 16 pictures of 64 by 64 side by side. Five are a plain tile with a power-up's sign, one has a crosshair too.
	bool Demands(const U32 width, const U32 height, const U8* blocks, const bool alpha, std::vector<U32>& picture)
	{
		if (width != 1024 || height != 64 || alpha)
			return false;
		Unpack(blocks, alpha, width, height, picture);
		const struct { int place; E_Icon icon; } tiles[] = { { 2, Icon_Missile }, { 3, Icon_Emp }, { 4, Icon_Railgun }, { 5, Icon_Minigun }, { 6, Icon_Nitro }, { 8, Icon_Minigun } };
		std::vector<U32> tile(64 * 64, 0xffffffff);
		for (int i = 0; i < 64 * 64; ++i)
			for (int t = 0; t < 5; ++t)
			{
				const U32 v = picture[i / 64 * 1024 + tiles[t].place * 64 + i % 64];
				tile[i] = (v & 0xff00) < (tile[i] & 0xff00) ? v : tile[i];
			}
		U32 plain = 0xffffffff;
		for (int y = 16; y < 48; ++y) for (int x = 8; x < 56; ++x) plain = (tile[y * 64 + x] & 0xff00) < (plain & 0xff00) ? tile[y * 64 + x] : plain;
		for (int y = 16; y < 48; ++y) for (int x = 8; x < 56; ++x) tile[y * 64 + x] = plain;
		for (const auto& t : tiles)
			for (int y = 0; y < 64; ++y)
				for (int x = 0; x < 64; ++x)
				{
					const bool cross = t.place == 8;
					if (cross && (x - 46) * (x - 46) + (y - 46) * (y - 46) < 17 * 17)
						continue;
					const float cover = cross ? Of(t.icon).Small(x - 26.f, y - 27.f, 0.55f) : Of(t.icon).Small(x - 32.f, y - 32.f, 0.68f);
					const U32 from = tile[y * 64 + x];
					U32 to = 0xff000000;
					for (int k = 0; k < 3; ++k)
						to |= (U32)((from >> (8 * k) & 255) * (1.f - cover) + 255.f * cover) << (8 * k);
					picture[y * 1024 + t.place * 64 + x] = to;
				}
		return true;
	}

	bool Picture(const char* name, const U32 width, const U32 height, const U8* blocks, const bool alpha, std::vector<U32>& picture)
	{
		if (!strcmp(name, "friend_demand_icons"))
			return Demands(width, height, blocks, alpha, picture);
		const bool main = !strcmp(name, "perk_sheet") || !strcmp(name, "perk_sheet_inverted"), more = !strcmp(name, "perk_sheet_support") || !strcmp(name, "perk_sheet_support_inverted");
		if ((!main && !more) || width != (U32)W)
			return false;
		// what the rows show, by C_UIPerkInfo's texture index; the last of the second strip is the super shield
		const E_Icon rows[] = { Icon_Railgun, Icon_Emp, Icon_Missile, Icon_Airstrike, Icon_Nitro, Icon_Minigun, Icon_Minigun, Icon_Shield, Icon_Count, Icon_Minigun };
		const E_Icon rowsMore[] = { Icon_Minigun, Icon_Minigun, Icon_Minigun, Icon_Minigun, Icon_Count };
		const int count = main ? 10 : 5;
		if (height < (U32)(count * H))
			return false;
		Unpack(blocks, alpha, width, height, picture);
		// The empty tile. In the plain strips signs are white on dark: the darkest of all rows. In the others
		// they are dark holes in a light tile: the lightest.
		std::vector<U32> tile(W * H);
		for (int i = 0; i < W * H; ++i)
			for (int k = 0; k < 4; ++k)
			{
				U32 best = picture[i] >> (8 * k) & 255;
				for (int r = 1; r < count; ++r)
				{
					const U32 v = picture[r * W * H + i] >> (8 * k) & 255;
					best = alpha ? std::max(best, v) : std::min(best, v);
				}
				tile[i] |= best << (8 * k);
			}
		// what is left of the old signs' edges
		for (int pass = 0; alpha && pass < 3; ++pass)
		{
			const std::vector<U32> before = tile;
			for (int y = 24; y < 72; ++y)
				for (int x = 28; x < 100; ++x)
				{
					int sum = 0;
					for (int j = -4; j <= 4; ++j) for (int i = -4; i <= 4; ++i) sum += before[(y + j) * W + x + i] >> 24;
					tile[y * W + x] = (before[y * W + x] & 0xffffff) | (U32)(sum / 81) << 24;
				}
		}
		for (int r = 0; r < count; ++r)
		{
			const E_Icon icon = main ? rows[r] : rowsMore[r];
			if (icon == Icon_Count)
				continue;
			const Sign& sign = Of(icon);
			for (int y = 0; y < H; ++y)
				for (int x = 0; x < W; ++x)
				{
					const float cover = sign.Cover(x, y);
					// The selected slot blooms: there the signs are an outline, dimmer inside, or they run together.
					float glow = 0.f, inside = 0.f;
					if (!alpha)
					{
						for (int j = -3; j <= 3; ++j) for (int i = -3; i <= 3; ++i) glow += sign.Cover(x + i, y + j) / 49.f;
						for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) inside += sign.Cover(x + i, y + j) / 9.f;
						inside = std::max(0.f, inside * 4.f - 3.f);
					}
					const U32 from = tile[y * W + x];
					U32 to = 0;
					for (int k = 0; k < 4; ++k)
					{
						const float v = (float)(from >> (8 * k) & 255), w = alpha ? (k == 3 ? v * (1.f - 0.6f * cover) : v * (1.f - cover)) : std::min(255.f, v + 40.f * glow) * (1.f - cover) + 255.f * (1.f - 0.45f * inside) * cover;
						to |= (U32)(k == 3 && !alpha ? v : w) << (8 * k);
					}
					picture[(r * H + y) * W + x] = to;
				}
		}
		if (!strcmp(name, "perk_sheet"))
			g_Strip = picture;
		return true;
	}

	const bool g_Connected = (Display::ResourceBundler::g_Blur2PCPicture = &Picture, true);
}

const std::vector<U32>& Strip() { return g_Strip; }
int Row(const E_Icon icon) { const int rows[] = { 2, 0, 3, 1, 5, 4, 7 }; return rows[icon]; }

} // namespace FreedomModIcons
} // namespace Game
