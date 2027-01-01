#ifndef GAMELOGIC_FREEDOMCOMMON_H
#define GAMELOGIC_FREEDOMCOMMON_H

// [Blur2PC] What the files of the weapons mod share. Not for other code.
#include <GameApp.h>
#include <Game/GameActors/Vehicles/VehicleActor.h>
#include <Game/GameActors/VehicleLogic/VehicleLogicActor.h>
#include <GameLogic/FreedomMod/FreedomMod.h>
#include <GameLogic/Layers/RaceBookLayer.h>
#include <GameLogic/Layers/RaceLogicLayer.h>
#include <cmath>

namespace Game
{
	namespace FreedomModCommon
	{
		typedef C_FreedomMod::V3 V3;
		typedef C_FreedomMod::Frame Frame;
		const float Pi = 3.14159265f;

		inline float Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
		inline V3 Cross(const V3& a, const V3& b) { return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
		inline float Length(const V3& a) { return sqrtf(Dot(a, a)); }
		inline V3 Unit(const V3& a) { const float l = Length(a); return l > 1e-5f ? a * (1.f / l) : V3(0, 0, 1); }
		inline V3 Mix(const V3& a, const V3& b, const float t) { return a * (1.f - t) + b * t; }
		inline float Clamp01(const float v) { return v < 0.f ? 0.f : v > 1.f ? 1.f : v; }

		// How near a line comes to a car's body, and where on the line.
		inline float GapToBody(const Frame& body, const V3& size, const V3& from, const V3& way, const float reach, V3& on)
		{
			float low = 0.f, high = reach;
			const auto gap = [&](const float t)
			{
				const V3 p = from + way * t - body.at;
				const V3 out(Maths::Max(fabsf(Dot(p, body.x)) - size.x, 0.f), Maths::Max(fabsf(Dot(p, body.y)) - size.y, 0.f), Maths::Max(fabsf(Dot(p, body.z)) - size.z, 0.f));
				return Length(out);
			};
			for (int i = 0; i < 40; ++i)	// the distance to a box has one valley along a line
			{
				const float a = low + (high - low) / 3.f, b = high - (high - low) / 3.f;
				if (gap(a) <= gap(b)) high = b; else low = a;
			}
			on = from + way * low;
			return gap(low);
		}

		inline C_RaceLogicLayer* Layer() { return C_GameApp::GetInstance()->GetRaceBookLayer()->GetRaceLogicLayer(); }
		inline Actors::C_VehicleLogicActor* Logic(const int vehicle) { return Layer()->GetLogicVehicleActor(vehicle); }
		inline Actors::C_VehicleActor* Car(const int vehicle) { return Logic(vehicle)->GetGraphicalActor(vehicle); }

		inline Frame Read(const Maths::HMat43& m)
		{
			Frame f;
			f.x = Unit(V3(m.AX())); f.y = Unit(V3(m.AY())); f.z = Unit(V3(m.AZ())); f.at = V3(m.AW());
			return f;
		}
		// The middle of the car's body, which GetExtents reaches out from.
		inline Frame Body(Actors::C_VehicleActor* car, const Maths::HMat43& matrix)
		{
			Frame f = Read(matrix);
			const V3 centre(car->Blur2PCBodyCentre());
			f.at = f.Point(centre.x, centre.y, centre.z);
			return f;
		}
		inline Frame Body(const int vehicle) { return Body(Car(vehicle), Car(vehicle)->GetMatrix()); }
		// The guns stand on the middle of the roof, so that the driver aims along the car. `roof`: over the body's middle.
		inline Frame GunMount(const Frame& body, const float roof, const bool backwards)
		{
			Frame f = body;
			f.at = body.Point(0.f, roof + 0.03f, backwards ? -0.25f : 0.05f);
			if (backwards) { f.z = f.z * -1.f; f.x = f.x * -1.f; }
			return f;
		}
		inline Frame RailMount(const Frame& body, const float roof, const bool backwards) { return GunMount(body, roof, backwards); }
		inline V3 RailMuzzle(const Frame& mount) { return mount.Point(0.f, 0.325f, 1.47f); }
		inline V3 GunMuzzle(const Frame& mount) { return mount.Point(0.f, 0.2f, 1.08f); }
		inline bool CanBeHit(const int vehicle)
		{
			Actors::C_VehicleLogicActor* actor = Logic(vehicle);
			return actor && !actor->IsWreckedOrEliminated() && !(actor->IsGhosted() && !actor->IsSecretlyGhosted());
		}
		// Loudness in both ears and the highs left of a sound that is loud up to `near_` metres.
		struct Heard { float left, right, cut; };
		inline Heard Hear(const V3& at, const V3& eye, const V3& eyeRight, const float near_)
		{
			const V3 way = at - eye;
			const float distance = Length(way), loud = Maths::Min(1.f, near_ / (distance + 0.35f * near_)), side = 0.8f * Dot(Unit(way), eyeRight);
			const Heard heard = { loud * sqrtf(0.5f * (1.f - side)), loud * sqrtf(0.5f * (1.f + side)), Maths::Max(600.f, 11000.f / (1.f + distance / 40.f)) };
			return heard;
		}
	}
}

#endif
