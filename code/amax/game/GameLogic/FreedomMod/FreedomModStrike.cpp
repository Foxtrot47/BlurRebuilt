#include "stdafx.h"

// [Blur2PC] See FreedomMod.h: the airstrike. An A-10 comes head-on at the race leader. Its rounds
// land along a wide strip that crosses the road at an angle, marked with arrows shortly before, and
// walk towards the leader; then it passes over. The times follow the player's recording, if there is one (FreedomModSound.h).
#include <Game/Game.h>
#include <GameLogic/FreedomMod/FreedomModCommon.h>
#include <GameLogic/FreedomMod/FreedomModSound.h>
#include <GameLogic/MultiplayerUtilities.h>
#include <GameLogic/Pickups/PickupsManager.h>
#include <GameLogic/RaceLogicCore/Core/RaceLogicCore.h>
#include <ai/AI_Amax.h>
#include <system/debug/Blur2PCAutomation.h>
#include <algorithm>

namespace Game
{

using namespace FreedomModCommon;

namespace
{
	const float StrikeLength = 84.f, StrikeAngle = 32.f;		// metres; degrees between the strip and the road
	const float StrikeHalf = 5.f, StrikeHit = 3.8f;		// the strip's half width; how far from its middle a car's bodywork is hit, so not at the edge; computer drivers are in all of it
	const float FleeFrom = 190.f, FleeBrake = 17.f, FleeTo = 0.42f, FleeSteer = 5.f;		// metres before the strip; m/s2; what is left of the speed; m/s2
	const int StrikeRounds = 100, StrikeBlast = 7;	// every so many of them go off in a fireball
	const float PlaneSpeed = 164.f, PlaneOver = 6.3f;		// m/s; when it is over the strip

	// A place on the race route some way ahead of a car: as far across the road as the car is now, or for a computer
	// driver on the racing line. Its height means nothing.
	bool OnRoute(const int vehicle, const float ahead, const float across, V3& at)
	{
		airacingtech::ITrackDataAI* data = AIAmax::AmaxAIR::Instance().GetTrackDataSystem();
		airacingtech::ISplineTracker* tracker = data ? AIAmax::AmaxAIR::Instance().GetAISplineTracker(vehicle) : NULL;
		if (!tracker || !tracker->GetLogicRoute())
			return false;
		// the one of several ways it has taken, unless that ends before; else the way all cars are counted on
		const airacingtech::RouteInfo* way = tracker->GetCurrentRoute();
		if (!way || !way->m_in || !way->m_pRoute || way->m_index < 1 || way->m_pRoute->GetStepSize() < 0.1f
			|| (!way->m_pRoute->IsLoopedTrack() && way->m_index + (int)(ahead / way->m_pRoute->GetStepSize()) + 2 >= way->m_pRoute->GetNumSegments()))
			way = tracker->GetLogicRoute();
		const airacingtech::AITrackDataRoutes* route = way == tracker->GetLogicRoute() ? data->GetTrackData()->m_TrackLogicData.m_pLogicRoute : way->m_pRoute;
		const int index = way->m_index;
		if (!route || route->GetStepSize() < 0.1f || index < 0 || index >= route->GetNumSegments())
			return false;
		const auto place = [&](const int i, const float offset) { Maths::HVec3 p; route->GetPositionFromOffset(Maths::HF32(offset), i, p); return V3(p); };
		const int here = Maths::Max(index, 1);
		const V3 right = place(here, 0.f), over = place(here, 1.f) - right;
		const float offset = Maths::Clamp(Dot(Body(vehicle).at - right, over) / Maths::Max(Dot(over, over), 1.f) + across / Maths::Max(Length(over), 1.f), 0.1f, 0.9f);
		const float steps = ahead / route->GetStepSize(), whole = floorf(steps);
		const int a = route->GetIndexOffset(here, (int)whole), b = route->GetIndexOffset(here, (int)whole + 1);
		at = Mix(place(a, offset), place(b, offset), steps - whole);
		if (!Car(vehicle)->IsFocusVehicle())
		{
			const auto line = [&](const int i) { Maths::HVec3 p; route->GetPositionFromLine(airacingtech::AITrackDataLines::TRACK_DATA_LINE_RACING, i, p); return V3(p); };
			at = Mix(at, Mix(line(a), line(b), steps - whole), Clamp01(ahead / 60.f));
		}
		return true;
	}
}

// Who an airstrike of this car goes for: the first that is not this car and has none on its way.
int C_FreedomMod::StrikeTarget(const int vehicle) const
{
	const auto struck = [this](const int i) { for (const Strike& s : m_Strikes) if (s.target == i && s.age < StrikeClear()) return true; return false; };
	int best = -1;
	for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
		if (i != vehicle && CanBeHit(i) && !struck(i) && Logic(i)->GetStillInRace() && !VehiclesAreTeammates((S8)vehicle, (S8)i)
			&& (best == -1 || Logic(i)->GetPositionInfo().mRacePosition < Logic(best)->GetPositionInfo().mRacePosition))
			best = i;
	return best;
}

void C_FreedomMod::CallStrike(const int vehicle)
{
	Strike strike;
	strike.firer = vehicle;
	strike.target = StrikeTarget(vehicle);
	strike.id = C_PickupsManager::Instance().AllocateUniqueId(vehicle);
	strike.age = strike.lift = 0.f;
	strike.marked = false;
	strike.landed = 0;
#ifndef CFG_GOLD
	static const bool none = getenv("BLUR_FREEDOM_NOSTRIKE") != NULL;	// to compare races
	if (none)
		return;
#endif
	if (strike.target != -1)
	{
		m_Strikes.push_back(strike);
		if (vehicle == m_Player)
			FreedomModSound::Once(FreedomModSound::Shot_Inbound, 1.f, 1.f, 20000.f);
	}
#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST"))
		Blur2PCAutomation::LogF("Freedom Mod: %.2f car %d calls an airstrike on car %d, position %d", Logic(0)->GetRLC()->GetRaceTime(), vehicle, strike.target, strike.target == -1 ? 0 : Logic(strike.target)->GetPositionInfo().mRacePosition);
#endif
}

// Chooses the strip: where the target will be when the rounds land, if it goes on as it does.
void C_FreedomMod::MarkStrike(Strike& strike)
{
	strike.marked = true;
	const Frame body = Body(strike.target);
	const V3 running(Car(strike.target)->GetVelocity());
	// the rounds are half way along the strip when the target is there
	const float reach = Maths::Max(Length(running), 12.f) * (StrikeLands() + 0.5f * StrikeSweep() - strike.age), across = Random(-1.5f, 1.5f);
	V3 middle, before, after, road_ = Unit(V3(body.z.x, 0.f, body.z.z));
	const bool route = OnRoute(strike.target, reach, across, middle) && Length(V3(middle.x - body.at.x, 0.f, middle.z - body.at.z)) < 1.2f * reach + 10.f;
	if (!route)
		middle = body.at + road_ * reach;
	else if (OnRoute(strike.target, Maths::Max(reach - 12.f, 0.f), across, before) && OnRoute(strike.target, reach + 12.f, across, after) && Length(V3(after.x - before.x, 0.f, after.z - before.z)) < 40.f)
		road_ = Unit(V3(after.x - before.x, 0.f, after.z - before.z));
	else
		road_ = Unit(V3(middle.x - body.at.x, 0.f, middle.z - body.at.z));
	const float angle = (Random(0.f, 1.f) < 0.5f ? -1.f : 1.f) * StrikeAngle * Pi / 180.f;
	const V3 way = road_ * -cosf(angle) + Cross(V3(0, 1, 0), road_) * sinf(angle);
	strike.across = Cross(V3(0, 1, 0), road_) * (angle < 0.f ? -1.f : 1.f);
	V3 from = middle - way * (0.5f * StrikeLength), to = middle + way * (0.5f * StrikeLength);
	strike.way = way;
	const int points = 24;
	// the road from the car on, step by step: what is far above the last step, as a bridge, is another one
	float last = body.at.y;
	const auto road = [&](const V3& at)
	{
		const V3 top(at.x, last + 3.f, at.z);
		const float down = WorldDistance(top, V3(0, -1, 0), 14.f);
		last = down < 14.f ? top.y - down : last;
		return V3(at.x, last, at.z);
	};
	for (int i = 1; i < 20; ++i)
		road(Mix(body.at, to, i / 20.f));
	strike.ground.resize(points + 1);
	strike.open.resize(points + 1);
	const V3 side = Cross(V3(0, 1, 0), way);
	for (int i = points; i >= 0; --i)
	{
		const V3 p = road(Mix(from, to, (float)i / points));
		strike.ground[i] = p;
		strike.open[i] = WorldDistance(p + V3(0, 1.f, 0), V3(0, 1, 0), 90.f) >= 89.f;	// a roof keeps the rounds off
		if (i % 2 || i == points || !strike.open[i])
			continue;
		// two arrow heads abreast, then one, as in a quincunx
		const float level = last;
		for (int k = -1; k <= 1; ++k)
			if (((i / 2) % 2 != 0) == (k == 0))
			{
				strike.arrows.push_back(road(p + side * (2.7f * k)));
				last = level;
			}
	}
	// over whatever stands on its way
	for (float t = strike.age; t < 9.f; t += 0.3f)
	{
		const V3 p = Plane(strike, t).at;
		const float top = p.y + 260.f, under = WorldDistance(V3(p.x, top, p.z), V3(0, -1, 0), 400.f);
		if (under < 400.f)
			strike.lift = Maths::Max(strike.lift, Maths::Min(top - under + 13.f - (p.y - strike.lift), 160.f));
	}
#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST"))
		Blur2PCAutomation::LogF("Freedom Mod: %.2f strip marked %.0f m ahead of car %d at %.0f m/s, %.0f m long, %s, %d of %d points open, plane raised %.0f m", Logic(0)->GetRLC()->GetRaceTime(), Dot(middle - body.at, body.z), strike.target, Length(running), StrikeLength, route ? "on the route" : "straight ahead", (int)std::count(strike.open.begin(), strike.open.end(), true), points + 1, strike.lift);
#endif
}

// Where the aeroplane is, seconds after the call: it dives on the strip, levels out over it, climbs and turns away.
C_FreedomMod::Frame C_FreedomMod::Plane(const Strike& strike, const float time)
{
	const V3 middle = strike.ground[strike.ground.size() / 2], side = Cross(V3(0, 1, 0), strike.way);
	const auto place = [&](const float t)
	{
		const float turn = Maths::Max(0.f, t - 7.2f), rise = t - 6.f;	// low, so that it is seen over the road ahead
		return middle + strike.way * (PlaneSpeed * (t - PlaneOver)) + side * (10.f * turn * turn) + V3(0, 16.f + strike.lift + (rise < 0.f ? 6.f : 3.f) * rise * rise, 0);
	};
	Frame f;
	f.at = place(time);
	f.z = Unit(place(time + 0.05f) - place(time - 0.05f));
	const V3 x = Unit(Cross(V3(0, 1, 0), f.z)), y = Cross(f.z, x);
	const float t = Clamp01((time - 7.f) / 1.1f), bank = 0.9f * t * t * (3.f - 2.f * t);
	f.x = x * cosf(bank) - y * sinf(bank);
	f.y = y * cosf(bank) + x * sinf(bank);
	return f;
}

C_FreedomMod::V3 C_FreedomMod::StrikePoint(const Strike& strike, const float along)
{
	const float place = Clamp01(along) * (strike.ground.size() - 1);
	const int i = Maths::Min((int)place, (int)strike.ground.size() - 2);
	return Mix(strike.ground[i], strike.ground[i + 1], place - i);
}

// Computer drivers who see the marks ahead of them brake hard and swerve, as a person has to: all who are in
// front of the one who called it, so that the whole leading group falls back. Some see them too late: they drive
// on into the rounds, and brake only when those have missed them.
void C_FreedomMod::FleeStrike(Strike& strike, const float dt)
{
	const int cars = Layer()->GetNumVehicles();
	strike.flee.resize(cars, 0.f);
	const V3 middle = StrikePoint(strike, 0.5f);
	for (int i = 0; i < cars; ++i)
	{
		if (i == strike.firer || Car(i)->IsFocusVehicle() || !CanBeHit(i) || Logic(i)->GetPositionInfo().mRacePosition > Logic(strike.firer)->GetPositionInfo().mRacePosition)
			continue;
		const Frame body = Body(i);
		const V3 way = middle - body.at, running(Car(i)->GetVelocity());
		const float speed = Length(running), ahead = Dot(way, body.z);
		if (strike.flee[i] == 0.f)
		{
			if (ahead < -10.f || ahead > FleeFrom || fabsf(Dot(way, body.x)) > 12.f + 0.35f * Maths::Max(ahead, 0.f))
				continue;
			strike.flee[i] = Maths::Max(speed, 1.f) * (Random(0, 1) < 0.4f ? -1.f : 1.f);
		}
		const bool late = strike.flee[i] < 0.f;
		if (speed < 8.f || (late ? strike.age < StrikeLands() + 0.6f * StrikeSweep() || std::find(strike.hit.begin(), strike.hit.end(), i) != strike.hit.end() : strike.age > StrikeLands() + StrikeSweep()))
			continue;
		const float brake = speed > FleeTo * fabsf(strike.flee[i]) ? FleeBrake : 0.f, steer = ahead > 0.f && brake > 0.f ? (i & 1 ? FleeSteer : -FleeSteer) * sinf(Clamp01((strike.age - (late ? StrikeLands() : StrikeMarks())) / (StrikeLands() - StrikeMarks())) * Pi) : 0.f;
		SharedPhysics::C_RigidBody& rigid = Car(i)->GetCollisionBody()->GetBody();
		rigid.AddImpulse(((running * (-brake / speed) + body.x * steer) * (dt * (float)rigid.Mass())).H());
	}
}

void C_FreedomMod::UpdateStrikes(const float dt)
{
	for (size_t s = 0; s < m_Strikes.size();)
	{
		Strike& strike = m_Strikes[s];
		const float before = strike.age;
		strike.age += dt;
		if (!strike.marked && !CanBeHit(strike.target))		// wrecked before the strip was chosen: the next one
		{
			const int other = StrikeTarget(strike.firer);
			if (other != -1)
				strike.target = other;
		}
		if (!strike.marked && strike.age >= StrikeMarks())
			MarkStrike(strike);
		if (strike.marked && strike.age < StrikeLands() + StrikeSweep() + 1.4f)
			FleeStrike(strike, dt);
		const float u0 = Clamp01((before - StrikeLands()) / StrikeSweep()), u1 = Clamp01((strike.age - StrikeLands()) / StrikeSweep());
		if (strike.marked && u1 > u0)
		{
			const V3 a = StrikePoint(strike, u0), b = StrikePoint(strike, u1), side = Cross(V3(0, 1, 0), strike.way);
			if (strike.open[(int)(u1 * (strike.open.size() - 1))])
			{
				for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
				{
					const Frame body = Body(i);
					if (i == strike.firer || !CanBeHit(i) || VehiclesAreTeammates((S8)strike.firer, (S8)i) || fabsf(body.at.y - b.y) > 4.f || std::find(strike.hit.begin(), strike.hit.end(), i) != strike.hit.end())
						continue;
					V3 on;
					const float gap = GapToBody(body, V3(Car(i)->GetExtents()), V3(a.x, body.at.y, a.z), strike.way, Length(b - a), on);
					if (gap > (Car(i)->IsFocusVehicle() ? StrikeHit : StrikeHalf + 1.f))
						continue;
					strike.hit.push_back(i);
#ifndef CFG_GOLD
					if (getenv("BLUR_FREEDOM_TEST"))
						Blur2PCAutomation::LogF("Freedom Mod: %.2f airstrike of car %d hits car %d%s at %.0f m/s", Logic(0)->GetRLC()->GetRaceTime(), strike.firer, i, i == strike.target ? " (target)" : "", Length(V3(Car(i)->GetVelocity())));
#endif
					Explode(body.at, 2.2f, i == m_Player ? 0.f : 0.4f);	// the player has to see where to go
					if (Hit(i, strike.firer, E_PICKUP_TYPE_SHOCK, E_PICKUP_HIT_TYPE_MAJOR, on - strike.way * 4.f, strike.id, true))
						Knock(i, V3(0, 4.f, 0) + strike.way * 4.f + side * Random(-3.5f, 3.5f), body.Point(Random(-1.f, 1.f), 0.f, Random(-2.f, 2.f)), 0.22f);
				}
			}
#ifndef CFG_GOLD
			if (getenv("BLUR_FREEDOM_TEST") && CanBeHit(strike.target))
			{
				const V3 off = Body(strike.target).at - b;
				Blur2PCAutomation::LogF("Freedom Mod: strip %.2f, target %.1f ahead of the round, %.1f aside, %.1f up", u1, Dot(off, strike.way), Dot(off, side), off.y);
			}
#endif
			for (; strike.landed < u1 * StrikeRounds; ++strike.landed)
			{
				const float u = (strike.landed + 0.5f) / StrikeRounds;
				if (!strike.open[(int)(u * (strike.open.size() - 1))])
					continue;
				const V3 at = StrikePoint(strike, u) + side * Random(-StrikeHalf, StrikeHalf) + V3(0, 0.1f, 0);
				if (strike.landed % StrikeBlast == StrikeBlast / 2)
				{
					Explode(at + V3(0, 0.5f, 0), Random(1.9f, 2.7f), 0.3f);
					if (strike.landed % (4 * StrikeBlast) < StrikeBlast)	// the recording has the small ones
					{
						const Heard heard = Hear(at, m_Eye, m_EyeRight, 28.f);
						FreedomModSound::Once(FreedomModSound::Shot_Boom, 0.8f * heard.left, 0.8f * heard.right, heard.cut);
					}
				}
				for (int k = 0; k < 2; ++k)		// each round bursts
				{
					const float hot = Random(0.3f, 0.6f);
					Particle fire = { at + V3(0, 0.3f, 0), V3(Random(-3, 3), Random(2, 6), Random(-3, 3)), V3(4.5f * hot, 1.8f * hot * hot, 0.35f * hot), 0.f, Random(0.2f, 0.45f), 0.4f, 1.1f, 0.9f, 3.f, 2.f, true };
					m_Particles.push_back(fire);
				}
				Particle flash = { at + V3(0, 0.3f, 0), V3(), V3(4.f, 2.4f, 0.9f), 0.f, 0.08f, 0.8f, 1.2f, 1.f, 0.f, 0.f, true };
				m_Particles.push_back(flash);
				for (int k = 0; k < 7; ++k)
					Spark(at, V3(Random(-7, 7), Random(3, 14), Random(-7, 7)) + strike.way * 6.f, V3(4.5f, 2.6f, 0.8f), 0.05f, Random(0.25f, 0.7f));
				const float grey = Random(0.22f, 0.4f);		// dust thrown up, then a cloud that stays
				Smoke(at, V3(Random(-1, 1), Random(7, 13), Random(-1, 1)) + strike.way * 3.f, grey, 0.35f, 1.7f, Random(0.9f, 1.5f), 0.5f);
				Smoke(at, V3(Random(-2, 2), Random(1, 3), Random(-2, 2)), grey, 0.5f, 2.4f, Random(1.6f, 2.8f), 0.38f);
			}
		}
		if (strike.age > 12.f) m_Strikes.erase(m_Strikes.begin() + s);
		else ++s;
	}
}

// What the player hears of them.
void C_FreedomMod::StrikeSounds(FreedomModSound::Scene& scene) const
{
	for (const Strike& strike : m_Strikes)
	{
		if (scene.strikes == FreedomModSound::Scene::Strikes)
			break;
		const V3 ground = strike.marked ? StrikePoint(strike, 0.5f) : Body(strike.target).at;
		Heard heard = Hear(ground, m_Eye, m_EyeRight, 170.f);
		if (strike.marked)
		{
			const Heard plane = Hear(Plane(strike, strike.age).at, m_Eye, m_EyeRight, 170.f);
			if (plane.left + plane.right > heard.left + heard.right)
				heard = plane;
		}
		FreedomModSound::Strike& s = scene.strike[scene.strikes++];
		s.id = strike.id;
		s.at = strike.age;
		// a recording in stereo: near its middle whatever the side
		const float both = 0.5f * (heard.left + heard.right);
		s.left = 0.6f * both + 0.4f * heard.left;
		s.right = 0.6f * both + 0.4f * heard.right;
		s.cut = Maths::Max(heard.cut, 2500.f);
	}
}

} // namespace Game
