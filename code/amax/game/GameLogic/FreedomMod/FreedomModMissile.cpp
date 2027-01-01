#include "stdafx.h"

// [Blur2PC] See FreedomMod.h: the missile. A seeker locks one car; the launcher comes out of the
// boot (or off the bed of a truck) and pushes the missile forwards out of its tube, as a
// Javelin does. It falls free for a second; then the motor lights, and it climbs and dives on
// the target. In the game it stays a shunt pickup
// (C_PickupShuntProjectile::Update hands its movement to Fly), so it can be shot down,
// shielded against and scored as before.
#include <Game/Game.h>
#include <GameLogic/FreedomMod/FreedomModCommon.h>
#include <GameLogic/FreedomMod/FreedomModSound.h>
#include <GameLogic/Layers/AmaxWorldLayer.h>
#include <GameLogic/MultiplayerUtilities.h>
#include <GameLogic/Pickups/PickupsManager.h>
#include <GameLogic/Pickups/PickupProjectileBase.h>
#include <GameLogic/Pickups/PickupClasses.h>
#include <GameLogic/RaceLogicCore/Core/RaceLogicCore.h>
#include <GameLogic/Structures/VehiclePickupInfo.h>
#include "GameAudio/GameAudioLayer.h"
#include <system/debug/Blur2PCAutomation.h>

namespace Game
{

using namespace FreedomModCommon;

namespace
{
	const float SeekerRange = 180.f,	// of computer drivers; the player's has no end
		 SeekerSeconds = 1.3f, WarningRange = 140.f;
	const float AcquireCone = 40.f, HoldSeconds = 1.f;	// degrees off ahead, for them
	const float OpenSeconds = 0.55f, StayOpenSeconds = 0.3f;
	const float PushSpeed = 6.9f, AsideSpeed = 2.4f, IgniteAfter = 1.f, LifeSeconds = 7.f, ChaseSeconds = 30.f;	// without a target, and with one
	const float Thrust = 240.f, TopSpeed = 115.f, TurnRate = 280.f;	// m/s2, m/s, degrees a second

	V3 Turn(const V3& from, const V3& to, const float degrees)
	{
		const float angle = acosf(Maths::Clamp(Dot(from, to), -1.f, 1.f)), step = degrees * Pi / 180.f;
		if (angle <= step || angle < 1e-4f)
			return to;
		V3 axis = to - from * Dot(from, to);
		if (Length(axis) < 1e-3f)	// straight back: any way round
			axis = Cross(from, fabsf(from.y) < 0.9f ? V3(0, 1, 0) : V3(1, 0, 0));
		return Unit(from * cosf(step) + Unit(axis) * sinf(step));
	}
	float DistanceToPath(const V3& p, const V3& a, const V3& b)
	{
		const V3 way = b - a;
		const float t = Clamp01(Dot(p - a, way) / Maths::Max(Dot(way, way), 1e-6f));
		return Length(p - (a + way * t));
	}
	bool Selected(const int vehicle)
	{
		const VehiclePickupInfo& info = Logic(vehicle)->GetPickupInfo();
		return info.mPickupStoreIndex >= 0 && info.mPickupStoreIndex < info.mPickupStore.Size() && info.mPickupStore[info.mPickupStoreIndex].mType == E_PICKUP_TYPE_SHUNT;
	}
}

// How far off another car is from where the driver looks (the player's camera, so also back; others
// look ahead), in degrees; more than half a circle if it cannot be a target. The missile itself is
// thrown up and turns to any side.
float C_FreedomMod::OffView(const int vehicle, const int other, const float range) const
{
	if (other == vehicle || other < 0 || other >= Layer()->GetNumVehicles() || !CanBeHit(other) || VehiclesAreTeammates((S8)vehicle, (S8)other))
		return 999.f;
	const Frame me = Body(vehicle);
	const View* view = ViewOf(vehicle);
	const V3 way = Body(other).at - me.at, look = view ? V3(view->toClip[3], 0.f, view->toClip[11]) : V3();
	const V3 ahead = Length(look) > 0.1f ? Unit(look) : me.z;
	const float distance = Length(way);
	return distance < 6.f || distance > range ? 999.f : acosf(Maths::Clamp(Dot(way, ahead) / distance, -1.f, 1.f)) * 180.f / Pi;
}

bool C_FreedomMod::Sees(const int vehicle, const int other) const
{
	const V3 from = Body(vehicle).Point(0, 0.8f, 0), way = Body(other).at - from;
	const float distance = Length(way);
	return WorldDistance(from, Unit(way), distance) > distance - 4.f;
}

bool C_FreedomMod::InView(const View& view, const int other) const
{
	const Frame body = Body(other);
	const V3 size(Car(other)->GetExtents());
	for (int k = 0; k < 7; ++k)
	{
		const float s = k == 1 || k == 3 ? -0.9f : 0.9f, e = k == 1 || k == 2 ? -0.9f : 0.9f;
		const V3 p = k == 0 ? body.at : k < 5 ? body.Point(s * size.x, 0.7f * size.y, e * size.z) : body.Point(0, k == 5 ? 0.95f * size.y : 0.f, k == 5 ? 0.f : 0.9f * size.z);
		const float* m = view.toClip;
		const float w = p.x * m[3] + p.y * m[7] + p.z * m[11] + m[15];
		if (w < 0.5f || fabsf(p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12]) > w || fabsf(p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13]) > w)
			continue;
		const float distance = Length(p - view.eye);
		if (WorldDistance(view.eye, Unit(p - view.eye), distance) > distance - 0.5f)
			return true;
	}
	return false;
}

// The car ahead that is easiest to point at, or -1.
int C_FreedomMod::Acquire(const int vehicle) const
{
	int best = -1;
	float bestScore = 1e9f;
	for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
	{
		const View* player = ViewOf(vehicle);
		const float off = OffView(vehicle, i, player ? 1e5f : SeekerRange);
		if (off > (player ? 180.f : AcquireCone))
			continue;
		const float score = off + 0.12f * Length(Body(i).at - Body(vehicle).at);
		if (score < bestScore && (player ? InView(*player, i) : Sees(vehicle, i)))
		{
			best = i;
			bestScore = score;
		}
	}
	return best;
}

// Whether the car may use this power-up now. If not, it keeps it.
bool C_FreedomMod::CanFire(const int vehicle, const E_PICKUP_TYPE type, const bool backwards)
{
	// a computer driver does not waste the railgun
	if (type == E_PICKUP_TYPE_BOMB && Active() && !Car(vehicle)->IsFocusVehicle())
		return RailLine(vehicle) == (backwards ? -1 : 1);
	if (type == E_PICKUP_TYPE_BLINDFIRE && Active() && !Car(vehicle)->IsFocusVehicle())	// nor the minigun
		return Aim(vehicle, backwards, 90.f, 3.5f) != -1;
	if (type == E_PICKUP_TYPE_SHOCK && Active())	// and computer drivers take turns with their airstrikes
	{
		for (const Strike& strike : m_Strikes)
			if (!Car(vehicle)->IsFocusVehicle() && strike.age < StrikeClear())
				return false;
		return StrikeTarget(vehicle) != -1;
	}
	if (type != E_PICKUP_TYPE_SHUNT || !Active())
		return true;
	m_Cars.resize(Layer()->GetNumVehicles());
	CarState& car = m_Cars[vehicle];
	bool ready = !car.launching && car.launched > IgniteAfter;
	if (View* view = ViewOf(vehicle))
	{
		ready = ready && view->target != -1 && view->lock >= 1.f;
		if (ready)		// else one on its way out would lose its own
			car.target = view->target;
		else
			view->denied = 0.7f;
	}
	else if (ready)
		ready = (car.target = Acquire(vehicle)) != -1;
	return ready;
}

void C_FreedomMod::PrepareLaunch(const int vehicle)
{
	m_Cars[vehicle].launching = true;
	const Frame body = Body(vehicle);
	const V3 way = Body(m_Cars[vehicle].target).at - body.at;
	const float across = Dot(way, body.x), ahead = Dot(way, body.z), level = Maths::Max(sqrtf(across * across + ahead * ahead), 0.1f);
	m_Cars[vehicle].side = across < 0.f ? -1.f : 1.f;
	m_Cars[vehicle].aimX = across / level;
	m_Cars[vehicle].aimZ = ahead / level;
#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST"))
		Blur2PCAutomation::LogF("Freedom Mod: %.2f car %d launches at %d, %.0f m away", Logic(0)->GetRLC()->GetRaceTime(), vehicle, m_Cars[vehicle].target, Length(way));
#endif
	if (View* view = ViewOf(vehicle))	// the next one needs a lock of its own
		view->lock = view->age = 0.f;
}

float C_FreedomMod::Deck(const int vehicle)	// height of the car's tail over the middle of its body
{
	CarState& car = m_Cars[vehicle];
	if (car.deck > -100.f)
		return car.deck;
	const Btl::Vector<Maths::HVec3>& shape = Car(vehicle)->GetCollisionCacheVertices();
	const V3 size(Car(vehicle)->GetExtents()), centre(Car(vehicle)->Blur2PCBodyCentre());
	float top = -size.y;
	for (int i = 0; i < shape.Size(); ++i)
	{
		const V3 p = V3(shape[i]) - centre;
		if (p.z < -0.72f * size.z)
			top = Maths::Max(top, p.y);
	}
	return car.deck = shape.Size() > 0 ? top : 0.1f * size.y;
}

float C_FreedomMod::Roof(const int vehicle)	// height of its middle over the middle of the body
{
	m_Cars.resize(Layer()->GetNumVehicles());
	CarState& car = m_Cars[vehicle];
	if (car.roof > -100.f)
		return car.roof;
	// what a ray from above meets of the car's own collision shape
	const Frame body = Body(vehicle);
	const float box = Car(vehicle)->GetExtents().Y(), above = box + 1.f;
	Actors::RaceLogicCore* core = C_GameApp::GetInstance()->GetRaceBookLayer()->GetAmaxWorldLayer()->GetRaceLogicCore();
	Collision::C_CollisionFilter filter(0xffffffff, 0xffffffff, 0, 0, 0, 0xffffffff, PolyFlags::kbVehicle);
	alignas(16) U8 memory[1024 * sizeof(void*)];
	SharedPhysics::C_SafeStack<true> stack(memory, 1024);
	Collision::C_Ray ray;
	ray.InitialiseRay(body.Point(0, above, 0).H(), body.at.H(), &filter);
	core->GetPhysicsScene()->DoRayTrace(ray, stack);
	const float found = ray.m_result.Hit() ? Dot(V3(ray.m_result.HitPoint()) - body.at, body.y) : -1.f;
	car.roof = found > 0.2f * box ? Maths::Min(found, box) : box;
#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST"))
		Blur2PCAutomation::LogF("Freedom Mod: roof of car %d at %.2f, box %.2f", vehicle, found, box);
#endif
	return car.roof;
}

// The launch tube: it lies across the car, comes out on the side the target is on, clear of the lid, and turns up and towards the target.
C_FreedomMod::Frame C_FreedomMod::Cradle(const int vehicle, const Frame& body, const V3& size, const float open)
{
	const bool boot = Car(vehicle)->Blur2PCHasBoot();
	const float out = boot ? Clamp01((open - 0.3f) / 0.7f) : open, rise = Clamp01(out / 0.55f), stand = Clamp01((out - 0.4f) / 0.6f);
	const float angle = 0.5f * Pi * stand * stand * (3.f - 2.f * stand), lift = rise * rise * (3.f - 2.f * rise);
	Frame f;
	const float side = m_Cars[vehicle].side;
	const V3 across = body.x * side, towards = (body.x * m_Cars[vehicle].aimX + body.z * m_Cars[vehicle].aimZ) * 0.7f + body.y * 0.714f;	// 45 degrees up
	f.z = Unit(across * cosf(angle) + towards * sinf(angle));
	f.x = Unit(Cross(across, towards));
	f.y = Cross(f.z, f.x);
	f.at = body.Point(side * 0.82f * stand, Deck(vehicle) + (boot ? -0.3f + 0.75f * lift : 0.15f + 0.45f * lift), -(boot ? 0.76f : 0.62f) * size.z);
	return f;
}

void C_FreedomMod::UpdateMissiles(const float dt)
{
	for (int i = 0; i < (int)m_Cars.size(); ++i)
	{
		CarState& car = m_Cars[i];
		car.launched += dt;
		if (!CanBeHit(i))
			car.launching = false;
		const bool wanted = car.launching || car.launched < StayOpenSeconds;	// not while aiming: a lid would be in the driver's view
		car.openBefore = car.open;
		car.open = Clamp01(car.open + (wanted ? dt : -dt) / OpenSeconds);
		Car(i)->Blur2PCSetBoot(1.15f * Clamp01(car.open / 0.4f));
		if (!car.launching || car.open < 1.f)
			continue;

		car.launching = false;
		car.launched = 0.f;
		PickupCreationStruct info(E_PICKUP_TYPE_SHUNT, E_PICKUP_SUB_TYPE_NORMAL, i);
		info.mTargetIdx = car.target;
		const Frame body = Body(i), cradle = Cradle(i, body, V3(Car(i)->GetExtents()), 1.f);
		Flight flight;
		flight.at = cradle.at;
		flight.speed = V3(Car(i)->GetVelocity()) + cradle.z * PushSpeed + body.x * (car.side * AsideSpeed);
		flight.nose = cradle.z;
		flight.side = cradle.x;
		flight.age = 0.f;
		flight.off = OffView(i, car.target, 1000.f);
		flight.lit = false;
		m_Flights[C_PickupsManager::Instance().CreatePickup(info)] = flight;
		// the gas that throws it out
		for (int k = 0; k < 14; ++k)
			Smoke(cradle.Point(0, 0, -0.5f), V3(Car(i)->GetVelocity()) * 0.95f - cradle.z * Random(1, 6) + V3(Random(-3, 3), Random(0.5f, 4), Random(-3, 3)), 0.8f, 0.08f, 0.45f, Random(0.3f, 0.6f), 0.25f);
		const Heard heard = Listen(cradle.at, 14.f);
		FreedomModSound::Once(FreedomModSound::Shot_Gas, heard.left, heard.right, heard.cut);
	}
	if (m_Tracked.empty() && m_Flights.size() > 32)	// none in the air: forget what never flew
		m_Flights.clear();
}

bool C_FreedomMod::Lit(const U32 id) const { const auto it = m_Flights.find(id); return it == m_Flights.end() || it->second.lit; }

// How high a point is over the ground, also if it is a little below it.
float C_FreedomMod::Height(const V3& at) const { return WorldDistance(at + V3(0, 1.5f, 0), V3(0, -1, 0), 8.f) - 1.5f; }

// One tick of the flight. False when it is over: with a car in `hit`, else against the world.
bool C_FreedomMod::Fly(const U32 id, const int firer, const int target, const float dt, Maths::HMat43& matrix, int& hit)
{
	hit = -1;
	const bool known = m_Flights.count(id) != 0;
	Flight& f = m_Flights[id];
	if (!known)		// not from a launcher
	{
		const Frame now = Read(matrix);
		f.at = now.at; f.nose = now.z; f.side = now.x; f.speed = V3(Car(firer)->GetVelocity()) + now.z * 20.f; f.age = IgniteAfter; f.off = 0.f; f.lit = true;
	}
	f.age += dt;

	const bool aimed = target >= 0 && target < Layer()->GetNumVehicles() && CanBeHit(target);
	V3 way = f.nose;
	float distance = 1e9f, fleeing = 0.f;
	if (aimed)
	{
		const V3 prey = Body(target).at, running(Car(target)->GetVelocity());
		distance = Length(prey - f.at);
		fleeing = Length(running);
		const float ahead = Maths::Min(distance / Maths::Max(Length(f.speed), 60.f), 1.2f) * Clamp01((distance - 12.f) / 25.f);
		// it climbs over the traffic and the crests, higher the further it has to go, and dives at the end
		const float over = Maths::Min(26.f, 0.32f * distance) * Clamp01((distance - 28.f) / 35.f);
		// and takes the first of these ways that nothing stands in
		const V3 lead = prey + running * ahead - f.at;
		const float heights[] = { over, 0.35f * over, 0.f }, look = Maths::Min(distance - 4.f, 45.f);
		way = Unit(lead + V3(0, over, 0));
		float most = -1.f;
		const V3 level = Unit(V3(lead.x, 0.f, lead.z)), aside(level.z, 0.f, -level.x);
		for (int k = 0; k < (distance > 40.f ? 7 : 3) && f.lit && look > 5.f; ++k)
		{
			// else up, steeper, or round it
			const V3 to = k < 3 ? Unit(lead + V3(0, heights[k], 0)) : Unit(level + V3(0, k == 4 ? 2.5f : 1.f, 0) + aside * (k == 5 ? 1.f : k == 6 ? -1.f : 0.f));
			const float clear = WorldDistance(f.at, to, look);
			if (clear > most + 2.f)
			{
				way = to;
				most = clear;
			}
			if (clear >= look - 0.5f)
				break;
		}
	}
	if (!f.lit)
	{
		f.speed.y -= 9.81f * dt;
		// it drifts on with the car's speed: a wall on the way lights the motor too, and the missile leaves it
		bool wall = false;
		const float drift = Length(f.speed) * dt;
		if (f.age > 0.1f && WorldDistance(f.at, Unit(f.speed), drift + 0.5f) < drift + 0.45f && Height(f.at) > 0.5f)
		{
			wall = true;
			f.speed = V3(0, Maths::Max(f.speed.y, 1.f), 0);
		}
		if (f.age > 0.35f)		// tips over as it falls, and comes to point the right way
			f.nose = Turn(f.nose, Unit(way + V3(0, 0.12f, 0)), 170.f * dt);
		// a slope coming up under it lights the motor early
		if (wall || f.age >= IgniteAfter || (f.age > 0.3f && f.speed.y < 0.f && Height(f.at) < 0.8f))
		{
			f.lit = true;
			Particle flash = { f.at - f.nose * 0.6f, f.speed, V3(5.f, 3.4f, 1.6f), 0.f, 0.16f, 0.5f, 1.6f, 1.f, 0.f, 0.f, true };
			m_Particles.push_back(flash);
			for (int k = 0; k < 18; ++k)
				Spark(f.at - f.nose * 0.6f, f.speed - f.nose * Random(4, 16) + V3(Random(-4, 4), Random(-4, 4), Random(-4, 4)), V3(4.f, 2.4f, 0.9f), 0.05f, Random(0.15f, 0.4f));
			for (int k = 0; k < 8; ++k)
				Smoke(f.at - f.nose * 0.7f, f.speed * 0.4f - f.nose * Random(3, 9), 0.75f, 0.2f, 1.1f, Random(0.7f, 1.3f), 0.45f);
		}
	}
	else
	{
		const float near_ = Clamp01((45.f - distance) / 30.f);	// all it has for the last bit
		f.nose = Turn(f.nose, way, (1.f + 0.8f * near_) * TurnRate * dt);
		// it cannot turn at full speed, so it holds back until it points at the target
		const float pointing = Clamp01(Dot(f.nose, way)), top = 35.f + (Maths::Max(TopSpeed, fleeing + 60.f + 0.1f * Maths::Min(distance, 600.f)) - 35.f) * pointing * pointing;
		float along = Dot(f.speed, f.nose);
		const V3 across = (f.speed - f.nose * along) * expf(-(8.f + 14.f * near_) * dt);
		along = along > top ? Maths::Max(top, along - 1.5f * Thrust * dt) : Maths::Min(top, along + Thrust * dt);
		f.speed = f.nose * along + across;
		// still turning round, or low on the way: it keeps off the road until the target is near
		const float height = distance > 14.f ? Height(f.at) : 1e3f;
		if (height < 1.6f)
			f.speed.y = Maths::Max(f.speed.y, 5.f * (1.6f - height) + 1.f);
	}
	f.side = Unit(f.side - f.nose * Dot(f.side, f.nose));

	V3 next = f.at + f.speed * dt;
	const float step = Length(next - f.at);
	const float life = aimed ? ChaseSeconds : LifeSeconds;
	bool over = f.age > life;
	if (f.lit && step > 1e-3f)
	{
		const float clear = WorldDistance(f.at, Unit(f.speed), step + 0.3f);
		if (clear < step + 0.25f)
		{
			// touches the road: skims it, also uphill. Only what is too steep for that stops it.
			over = true;
			const V3 level = Unit(V3(f.speed.x, 0.f, f.speed.z));
			for (const float rise : { 0.f, 0.2f, 0.45f })
			{
				const V3 along = Unit(level + V3(0, rise, 0)), from = f.at + V3(0, 0.15f, 0);
				if (!aimed || WorldDistance(from, along, step + 0.5f) < step + 0.45f)
					continue;
				f.speed = along * Length(f.speed);
				next = from + f.speed * dt;
				f.nose = Dot(f.nose, along) > 0.f ? Unit(V3(f.nose.x, Maths::Max(f.nose.y, rise), f.nose.z)) : f.nose;
				over = f.age > life;
				break;
			}
			if (over && aimed && Dot(Unit(f.speed), way) < 0.5f)
			{
				// still carried off by the car's speed while the motor turns it round: it stops there instead
				over = f.age > life;
				f.speed = f.nose * Maths::Max(0.f, Dot(f.speed, f.nose)) * 0.5f + V3(0, 1.5f, 0);
				next = f.at;
			}
			else if (over)
				next = f.at + Unit(f.speed) * Maths::Max(0.f, clear - 0.2f);
		}
		float nearest = 1e9f;
		for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
		{
			const float reach = i == target ? 2.4f : 1.6f, gap = i == firer || !CanBeHit(i) ? 1e9f : DistanceToPath(Body(i).at, f.at, next);
			if (gap < reach && gap < nearest)
			{
				nearest = gap;
				hit = i;
			}
		}
	}
	f.at = next;
	matrix.AX(f.side.H()); matrix.AY(Cross(f.nose, f.side).H()); matrix.AZ(f.nose.H()); matrix.AW(f.at.H());
#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST") && (hit != -1 || over))
		Blur2PCAutomation::LogF("Freedom Mod: missile of car %d at %d, %.0f degrees off, ended after %.2f s, %.1f m from it, %.1f m up, flying %.0f degrees off it: %s %d", firer, target, f.off, f.age, aimed ? Length(Body(target).at - f.at) : -1.f, Height(f.at), acosf(Maths::Clamp(Dot(Unit(f.speed), way), -1.f, 1.f)) * 180.f / Pi, hit != -1 ? "hit" : f.age > life ? "burnt out" : "world", hit);
#endif
	return hit == -1 && !over;
}

// ------------------------------------------------------------------ the players' seekers, and what is heard

void C_FreedomMod::Seek(const float dt)
{
	const auto core = Logic(0)->GetRLC();
	const int views = Maths::Min((int)Framework::C_ApplicationBase::GetInstance()->GetSplitscreenViewCount(), (int)Views);
	for (int i = 0; i < Views; ++i)
	{
		const int vehicle = i < views ? core->GetViewportFocusVehicleIndex((U8)i) : -1;
		m_Views[i].vehicle = vehicle >= 0 && vehicle < Layer()->GetNumVehicles() && Car(vehicle)->IsFocusVehicle() ? vehicle : -1;
		Seek(m_Views[i], dt);
	}
}

void C_FreedomMod::Seek(View& view, const float dt)
{
	view.denied = Maths::Max(0.f, view.denied - dt);
	view.step = 0.f;
	const int me = view.vehicle;
	// only with a missile selected, and not while one is on its way out
	if (me == -1 || !Selected(me) || !CanBeHit(me) || m_Cars[me].jam > 0.f || m_Cars[me].launching || m_Cars[me].launched < IgniteAfter)
	{
		view.target = -1;
		view.Unlock();
		return;
	}
	// one car at a time: it is kept until it gets away, whoever else drives by
	if (view.target != -1)
	{
		if (!CanBeHit(view.target))
			view.lost = HoldSeconds;
		else if (!InView(view, view.target))
			view.lost += dt;
		else
			view.lost = 0.f;
		if (view.lost >= HoldSeconds)
			view.target = -1;
	}
	if (view.target == -1)
	{
		view.target = Acquire(me);
		view.Unlock();
	}
	if (view.target != -1)
	{
		view.step = view.lock < 1.f ? dt / SeekerSeconds : 0.f;
		view.lock = Maths::Min(1.f, view.lock + view.step);
		if (view.lock >= 1.f)
			view.age += dt;
	}
	Logic(me)->GetPickupInfo().mCurrentTargetIdx = view.target;
}

void C_FreedomMod::Sounds(const float dt)
{
	FreedomModSound::Scene scene = FreedomModSound::Scene();
	const float setting = C_GameApp::GetInstance()->GetGameAudioLayer()->Blur2PCSFXVolume() / 9.f;
	scene.volume = setting * setting;
	scene.music = C_GameApp::GetInstance()->GetGameAudioLayer()->Blur2PCRaceMusic() / 9.f;
	bool players = false;
	for (const View& view : m_Views)
	{
		if (view.vehicle == -1)
			continue;
		players = true;
		scene.denied = scene.denied || view.denied > 0.45f;
		if (view.target == -1 || (scene.seeking && view.lock + view.age <= scene.lock + scene.lockAge))	// one tone for all: of who is furthest
			continue;
		scene.seeking = true;
		scene.lock = view.lock;
		scene.lockAge = view.age;
	}
	if (!players)
		return;

	ActivePickupList& list = C_PickupsManager::Instance().GetActivePickupList();
	for (ActivePickupList::Iterator it = list.Begin(); it != list.End(); it++)
	{
		C_PickupBase* pickup = it->GetValue();
		const auto found = pickup ? m_Tracked.find(pickup->GetUid()) : m_Tracked.end();
		if (found == m_Tracked.end() || found->second.type != E_PICKUP_TYPE_SHUNT)
			continue;
		const Tracked& t = found->second;
		const V3 speed = (t.now.at - t.before.at) * (1.f / dt);
		if (Lit(found->first) && scene.motors < FreedomModSound::Scene::Motors)
		{
			int by = 0;
			const Heard heard = Listen(t.now.at, 13.f, &by);
			const float leaving = Dot(Unit(t.now.at - m_Views[by].eye), speed - V3(Car(m_Views[by].vehicle)->GetVelocity()));
			FreedomModSound::Motor& motor = scene.motor[scene.motors++];
			motor.id = found->first;
			motor.left = heard.left;
			motor.right = heard.right;
			motor.cut = heard.cut;
			motor.pitch = Maths::Clamp(343.f / Maths::Max(343.f + leaving, 100.f), 0.6f, 1.7f);
		}
		const View* victim = pickup->GetClassType() == E_PickupClass_ShuntProjectile ? ViewOf(((C_PickupProjectile*)pickup)->Blur2PCTarget()) : NULL;
		const float distance = victim ? Length(Body(victim->vehicle).at - t.now.at) : WarningRange;
		if (victim && t.firer != victim->vehicle && distance < WarningRange)
			scene.incoming = Maths::Max(scene.incoming, Maths::Clamp(1.f - (distance - 8.f) / (WarningRange - 8.f), 0.02f, 1.f));
	}
	StrikeSounds(scene);
	for (const Gun& gun : m_Guns)
		if (scene.guns < FreedomModSound::Scene::Guns)
		{
			const Heard heard = Listen(Body(gun.vehicle).at, 14.f);
			const FreedomModSound::Burst burst = { gun.vehicle, heard.left, heard.right, heard.cut };
			scene.gun[scene.guns++] = burst;
		}
	FreedomModSound::Play(scene);
#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST"))
	{
		static int state = -1;
		const int now = (scene.seeking ? scene.lock >= 1.f ? 2 : 1 : 0) + (scene.incoming > 0.f ? 10 : 0) + (scene.denied ? 20 : 0) + 100 * scene.motors + 10000 * (m_Views[0].target + 1) + 1000000 * (m_Views[1].target + 1);
		if (now != state)
			Blur2PCAutomation::LogF("Freedom Mod: %.2f sound: seeker %s at %d/%d, incoming %.2f, motors %d%s", Logic(0)->GetRLC()->GetRaceTime(), scene.seeking ? scene.lock >= 1.f ? "steady" : "beeping" : "off", m_Views[0].target, m_Views[1].target, scene.incoming, scene.motors, scene.denied ? ", refused" : "");
		state = now;
	}
#endif
}

} // namespace Game
