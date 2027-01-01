#include "stdafx.h"

// [Blur2PC] See FreedomMod.h: what the weapons do. Their looks are in FreedomModRender.cpp.
#include <Game/Game.h>
#include <Game/GameActors/Components/GameComponents.h>
#include <Game/GameActors/Components/VehicleLogic/VLC_Pickups.h>
#include <Game/GameActors/Components/Messages/VehicleLogicMessages.h>
#include <Game/GameActors/Components/Messages/AudioMessages.h>
#include <Game/GameActors/Vehicles/VehicleActor.h>
#include <Game/GameActors/VehicleLogic/VehicleLogicActor.h>
#include <Game/GameWorld/GameWorld.h>
#include <GameLogic/FreedomMod/FreedomMod.h>
#include <GameLogic/FreedomMod/FreedomModCommon.h>
#include <GameLogic/FreedomMod/FreedomModIcons.h>
#include <GameLogic/FreedomMod/FreedomModSound.h>
#include <Game/Messaging/PickupActorMessages.h>
#include <GameLogic/Layers/AmaxWorldLayer.h>
#include <GameLogic/Layers/RaceBookLayer.h>
#include <GameLogic/Layers/RaceLogicLayer.h>
#include <GameLogic/MultiplayerUtilities.h>
#include <GameLogic/Pickups/PickupsManager.h>
#include <GameLogic/RaceLogicCore/Core/RaceLogicCore.h>
#include <GameLogic/Structures/LevelState.h>
#include <GameApp.h>
#include "GameAudio/GameAudioLayer.h"
#include "GameAudio/PickupSubsystem.h"
#include <system/debug/Blur2PCAutomation.h>
#include <algorithm>
#include <cmath>

Debug::Bool g_FreedomModEnable("Perks.FreedomMod.Enable", true, Debug::Persist());

namespace Game
{

using namespace FreedomModCommon;

namespace
{
	const float RailCool = 0.9f, RailCore = 0.5f, RailField = 1.5f;	// metres from a car's bodywork to the beam
	const float RailKnock = 15.f, RailFieldKnock = 9.f, RailKick = 9.f, RailBoost = 13.f;	// m/s
	const float GunRange = 200.f, GunSeconds = 3.28f, GunSpinUp = 0.48f, GunRate = 18.f, GunSpread = 1.1f;	// rounds a second, degrees
	const int   GunRoundsPerHit = 13;	// so at most four hits in a burst
	const float MissileInner = 0.f, MissileOuter = 7.f;
	const float ShieldReach = 6.5f, ShieldPause = 2.5f;

}

C_FreedomMod& C_FreedomMod::Instance() { static C_FreedomMod instance; return instance; }

C_FreedomMod::C_FreedomMod() : m_Views(), m_Time(0.f), m_Seed(1)
{
	for (View& view : m_Views)
		view.vehicle = view.target = -1;
}

int C_FreedomMod::CurrentView() { return Maths::Clamp((int)Framework::C_ApplicationBase::GetInstance()->GetCurrentSplitscreenView(), 0, (int)Views - 1); }

const C_FreedomMod::View* C_FreedomMod::ViewOf(const int vehicle) const
{
	for (const View& view : m_Views)
		if (view.vehicle == vehicle && vehicle != -1)
			return &view;
	return NULL;
}

Heard C_FreedomMod::Listen(const V3& at, const float near_, int* by) const
{
	Heard best = { 0.f, 0.f, 600.f };
	int listeners = 0;
	for (int i = 0; i < Views; ++i)
	{
		const View& view = m_Views[i];
		if (view.vehicle == -1)
			continue;
		++listeners;
		const Heard heard = Hear(at, view.eye, view.right, near_);
		if (heard.left * heard.left + heard.right * heard.right <= best.left * best.left + best.right * best.right)
			continue;
		best = heard;
		if (by)
			*by = i;
	}
	if (listeners > 1)	// one pair of speakers for all of them: what is on the left of one is not for the others
		best.left = best.right = sqrtf(0.5f * (best.left * best.left + best.right * best.right));
	return best;
}

bool C_FreedomMod::Active()
{
	if (!g_FreedomModEnable)
		return false;
	C_RaceBookLayer* book = C_GameApp::GetInstance() ? C_GameApp::GetInstance()->GetRaceBookLayer() : NULL;
	return book && book->GetGameModePtr() && !book->GetGameModePtr()->IsNetwork();
}

void C_FreedomMod::Clear()
{
	m_Particles.clear(); m_Beams.clear(); m_Rings.clear(); m_Emps.clear(); m_Bolts.clear(); m_Guns.clear(); m_Tracers.clear(); m_OnTrack.clear(); m_Rails.clear(); m_Strikes.clear();
	FreedomModSound::Silence();
	for (View& view : m_Views) { view.Unlock(); view.target = view.vehicle = -1; }
	m_Flights.clear();
	m_Time = 0.f; m_Tracked.clear(); m_Cars.clear(); m_AlreadyHit.clear(); m_Hidden.clear(); m_Screen.clear(); m_Knocked.clear();
}

float C_FreedomMod::Random(const float from, const float to)
{
	m_Seed = m_Seed * 1664525u + 1013904223u;
	return from + (to - from) * ((m_Seed >> 8) & 0xffff) / 65535.f;
}

// ------------------------------------------------------------------ effects of the original power-ups

bool C_FreedomMod::Hides(const RLPickupSpecialFX* effects)
{
	if (!effects || !Active())
		return false;
	if (m_Hidden.empty())
	{
		const E_PICKUP_TYPE types[] = { E_PICKUP_TYPE_SHUNT, E_PICKUP_TYPE_BARGE, E_PICKUP_TYPE_BOMB, E_PICKUP_TYPE_SHIELD, E_PICKUP_TYPE_BLINDFIRE, E_PICKUP_TYPE_NITROUS, E_PICKUP_TYPE_SHOCK };
		const auto hide = [this](const XtArray<RLPickupSpecialFX>& list) { if (list.count > 0) m_Hidden.push_back(list.elements); };
		for (int t = 0; t < 7; ++t)
		{
			const RLPickupType* type = RLDatabase::Instance().GetPickupType(types[t]);
			if (!type)
				continue;
			const RLPickupLevel* levels[] = { type->mNormal.Object(), type->mDoubleTap.Object(), type->mReversed.Object(), type->mReversedDoubleTap.Object() };
			for (int l = 0; l < 4; ++l)
			{
				if (!levels[l] || !levels[l]->mSpecialFX)
					continue;
				const RLSpecialFXBase& fx = *levels[l]->mSpecialFX;
				const size_t before = m_Hidden.size();
				hide(fx.mChargingSpecialFX); hide(fx.mFiredSpecialFX); hide(fx.mHitVehicleSpecialFX); hide(fx.mShieldedSpecialFX);
				if (types[t] == E_PICKUP_TYPE_NITROUS)
					m_Screen.insert(m_Screen.end(), m_Hidden.begin() + before, m_Hidden.end());
			}
			// the lists of a type's own belong to its normal level; the classes read them from there
			if (!levels[0] || !levels[0]->mSpecialFX)
				continue;
			const RLSpecialFXBase* own = levels[0]->mSpecialFX;
			switch (types[t])
			{
			case E_PICKUP_TYPE_SHUNT:
			{
				const RLShuntSpecialFX& fx = *(const RLShuntSpecialFX*)own;
				hide(fx.mProjectileSpecialFX); hide(fx.mProjectileDroppedSpecialFX); hide(fx.mHitEnvironmentSpecialFX); hide(fx.mExplosionSpecialFX);
				break;
			}
			case E_PICKUP_TYPE_SHIELD:		hide(((const RLShieldSpecialFX*)own)->mShieldDomeSpecialFX); break;
			case E_PICKUP_TYPE_BARGE:		hide(((const RLBargeSpecialFX*)own)->mFiredFixedPositionSpecialFX); break;
			default: break;
			}
		}
		if (m_Hidden.empty())
			return false;	// the database is not loaded yet
	}
	return std::find(m_Hidden.begin(), m_Hidden.end(), effects) != m_Hidden.end();
}

bool C_FreedomMod::OwnPickup(const E_PICKUP_TYPE type) const
{
	return Active() && !FreedomModIcons::Strip().empty() && (type == E_PICKUP_TYPE_SHUNT || type == E_PICKUP_TYPE_BOMB || type == E_PICKUP_TYPE_SHOCK || type == E_PICKUP_TYPE_BARGE
		|| type == E_PICKUP_TYPE_BLINDFIRE || type == E_PICKUP_TYPE_NITROUS || type == E_PICKUP_TYPE_SHIELD);
}

void C_FreedomMod::UpdatePickups()
{
	m_OnTrack.clear();
	Layer()->Blur2PCPickups([this](::Actors::PickupPositionActor* actor)
	{
		if (!actor->IsActive() || !OwnPickup(actor->GetEnumPickupType()))
			return;
		const OnTrack pickup = { actor->GetEnumPickupType(), V3(actor->GetMatrix().AW()), actor->Blur2PCFaint() };
		m_OnTrack.push_back(pickup);
	});
}

bool C_FreedomMod::KeepsScreen(const RLPickupSpecialFX* effects) const { return std::find(m_Screen.begin(), m_Screen.end(), effects) != m_Screen.end(); }

// ------------------------------------------------------------------ hits

int C_FreedomMod::Damage(const E_PICKUP_TYPE type, const E_PICKUP_HIT_TYPE hit, const int bar, const int original) const
{
	const bool major = hit != E_PICKUP_HIT_TYPE_MINOR;
	float bars;	// cars have three to five of them, and ExtraHealthBars
	switch (type)
	{
	case E_PICKUP_TYPE_SHOCK:		bars = 2.5f; break;					// airstrike
	case E_PICKUP_TYPE_BOMB:		bars = major ? 3.f : 0.5f; break;	// railgun, and the field around the beam
	case E_PICKUP_TYPE_SHUNT:		bars = major ? 1.5f : 0.5f; break;	// missile, and its splash
	case E_PICKUP_TYPE_BARGE:		bars = 0.5f; break;					// EMP: mostly disables
	case E_PICKUP_TYPE_BLINDFIRE:	bars = 0.5f; break;					// a burst of the minigun
	default:						return original;
	}
	return (int)(bars * bar);
}

void C_FreedomMod::Jam(const int victim, const float seconds, const float slowdown)
{
	Actors::C_VehicleLogicActor* actor = Logic(victim);
	if (actor->pPickupComponent)
		((Components::C_VehicleComponent_Pickups*)actor->pPickupComponent)->Blur2PCJam(seconds);
	if (slowdown < 1.f)
		Car(victim)->GetFakeSpeed()->Start(Actors::E_FAKE_SPEED_BRAKE, actor->GetPositionInfo().mSpeedInMph * slowdown);
	if (victim < (int)m_Cars.size())
	{
		m_Cars[victim].jam = seconds;
		m_Cars[victim].nitro = 0.f;
	}
}

// A blow: the car keeps a part of its speed, is pushed by `change` (m/s) at a point of its body, and turns as that makes it.
void C_FreedomMod::Knock(const int vehicle, const V3& change, const V3& at, const float keep)
{
	SharedPhysics::C_RigidBody& body = Car(vehicle)->GetCollisionBody()->GetBody();
	const V3 centre(body.CenterOfRotation());
	body.AddImpulse(body.m_LinearMomentum * (keep - 1.f));
	body.ApplyImpulseWorldSpace((change * (float)body.Mass()).H(), (centre + (at - centre)).H());
	const float spin = Length(V3(body.m_AngularVelocity)), most = 5.5f;
	if (spin > most)
		body.AddAngularImpulse(body.m_AngularMomentum * (most / spin - 1.f));
}

bool C_FreedomMod::Hit(const int victim, const int firer, const E_PICKUP_TYPE type, const E_PICKUP_HIT_TYPE hit, const V3& from, const U32 id, const bool physical)
{
	if (!CanBeHit(victim))
		return false;
	Actors::C_VehicleLogicActor* actor = Logic(victim);
	const Maths::HMat43 matrix = Car(victim)->GetMatrix();
	const V3 way = Unit(V3(matrix.AW()) - from);
	PickupHitInfo info;
	info.mPosition = (V3(matrix.AW()) - way).H();
	info.mDirection = way.H() * matrix.Rotation().Inverse();
	const E_TARGETTING_DIRECTION side = Dot(way, V3(matrix.AX())) > 0.f ? E_TARGETTING_DIRECTION_LEFT : E_TARGETTING_DIRECTION_RIGHT;	// the side it came from
	if (!actor->pPickupComponent)
		return false;
	const bool shielded = actor->mShieldTime > 0.f;
	actor->pPickupComponent->AttemptHitByPickup(type, E_PICKUP_SUB_TYPE_NORMAL, hit, firer, side, id, !physical, info, 0);
	return !shielded;
}

bool C_FreedomMod::React(const int victim, const int firer, const E_PICKUP_TYPE type, const E_PICKUP_HIT_TYPE hit, const U32 id, const bool noPhysical)
{
	if (!Active())
		return false;
	if (VehiclesAreTeammates((S8)victim, (S8)firer))
		return false;
	if (type == E_PICKUP_TYPE_SHUNT)
		m_AlreadyHit[id].push_back(victim);
	if (noPhysical)
		return false;
	switch (type)
	{
	case E_PICKUP_TYPE_BOMB:	// railgun: the car the beam goes through loses its power-ups for a moment
		if (hit == E_PICKUP_HIT_TYPE_MAJOR)
			Jam(victim, 1.f, 1.f);	// Shoot throws it
		return true;
	case E_PICKUP_TYPE_SHOCK:	// airstrike: UpdateStrikes throws it
		Jam(victim, 1.5f, 1.f);
		return true;
	case E_PICKUP_TYPE_BARGE:	// EMP: dead electronics instead of a shove
		Jam(victim, 3.5f, 0.55f);
		return true;
	default:
		return false;
	}
}

void C_FreedomMod::Blast(const V3& at, const float inner, const float outer, const int firer, const E_PICKUP_TYPE type, const U32 id)
{
	const std::vector<int> done = m_AlreadyHit[id];
	for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
	{
		if (std::find(done.begin(), done.end(), i) != done.end() || (i == firer && type == E_PICKUP_TYPE_SHUNT))
			continue;
		const float distance = Length(Body(i).at - at);
		if (distance > outer)
			continue;
		const bool close = distance <= inner;
		if (Hit(i, firer, type, close ? E_PICKUP_HIT_TYPE_MAJOR : E_PICKUP_HIT_TYPE_MINOR, at, id, close) && !close)
		{
			const V3 way = Body(i).at - at;
			Car(i)->GetFakePhysics()->Start(Dot(way, V3(Car(i)->GetMatrix().AX())) > 0.f ? Actors::E_FAKE_PHYSICS_JINK_BARGE_MINOR_RIGHT : Actors::E_FAKE_PHYSICS_JINK_BARGE_MINOR_LEFT);
		}
	}
	m_AlreadyHit.erase(id);
}

// ------------------------------------------------------------------ aiming and firing

int C_FreedomMod::Aim(const int vehicle, const bool backwards, const float range, const float degrees) const
{
	const Frame me = Body(vehicle);
	const V3 forward = backwards ? me.z * -1.f : me.z;
	const float narrow = cosf(degrees * 3.14159265f / 180.f);
	int best = -1;
	float bestDistance = range;
	for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
	{
		if (i == vehicle || !CanBeHit(i) || VehiclesAreTeammates((S8)vehicle, (S8)i))
			continue;
		const V3 way = Body(i).at - me.at;
		const float distance = Length(way);
		if (distance < bestDistance && distance > 1.f && Dot(way, forward) > narrow * distance)
		{
			best = i;
			bestDistance = distance;
		}
	}
	return best;
}

C_FreedomMod::V3 C_FreedomMod::RailWay(const int vehicle, const bool backwards, const V3& muzzle, int& through) const
{
	const Frame me = Body(vehicle);
	const V3 ahead = backwards ? me.z * -1.f : me.z, level = Unit(V3(ahead.x, 0.f, ahead.z));
	const float own = ahead.y / Maths::Max(sqrtf(ahead.x * ahead.x + ahead.z * ahead.z), 0.3f);
	const int cars = Layer()->GetNumVehicles();
	const auto count = [&](const V3& way)
	{
		int met = 0;
		float reach = -1.f;
		for (int i = 0; i < cars; ++i)
		{
			V3 on;
			if (i == vehicle || Dot(Body(i).at - muzzle, way) < -5.f || !CanBeHit(i) || VehiclesAreTeammates((S8)vehicle, (S8)i) || GapToBody(Body(i), V3(Car(i)->GetExtents()), muzzle, way, RailRange(), on) > RailCore)
				continue;
			if (reach < 0.f)
				reach = WorldDistance(muzzle, way, RailRange());
			met += Length(on - muzzle) <= reach;
		}
		return met;
	};
	V3 way = Unit(level + V3(0, own, 0));
	float slope = own;
	through = count(way);
	for (int k = 1; k <= 24; ++k)	// outwards from where the car points, up to 7 degrees
	{
		const float s = own + 0.01f * ((k + 1) / 2) * (k & 1 ? 1.f : -1.f);
		const V3 other = Unit(level + V3(0, s, 0));
		const int met = count(other);
		if (met > through)
		{
			through = met;
			way = other;
			slope = s;
		}
	}
	// into the road, by a dip of the nose or behind a car: higher, as long as that misses nobody
	for (int k = 0; k < 12; ++k)
	{
		const float reach = WorldDistance(muzzle, way, RailRange());
		if (reach >= RailRange() || reach < 1.f || Height(muzzle + way * (reach - 1.f)) > 0.35f)
			break;
		slope += 0.01f;
		const V3 higher = Unit(level + V3(0, slope, 0));
		if (count(higher) < through)
			break;
		way = higher;
	}
	return way;
}

// Where a computer driver has a car in line for its railgun: 1 ahead, -1 behind, 0 nowhere.
int C_FreedomMod::RailLine(const int vehicle)
{
	const Frame me = Body(vehicle);
	const float roof = Roof(vehicle);
	for (int way = 1; way >= -1; way -= 2)
	{
		const V3 muzzle = RailMuzzle(RailMount(me, roof, way < 0)), ahead = me.z * (float)way, level = Unit(V3(ahead.x, 0.f, ahead.z));
		for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
		{
			if (i == vehicle || !CanBeHit(i) || VehiclesAreTeammates((S8)vehicle, (S8)i))
				continue;
			const Frame other = Body(i);
			const float along = Dot(other.at - muzzle, level);
			V3 on;
			if (along > 2.f && along < (way > 0 ? 132.f : 77.f) && GapToBody(other, V3(Car(i)->GetExtents()), muzzle, Unit(level + V3(0, (other.at.y - muzzle.y) / along, 0)), 200.f, on) <= RailCore && Sees(vehicle, i))
				return way;
		}
	}
	return 0;
}

float C_FreedomMod::WorldDistance(const V3& from, const V3& direction, const float range) const
{
	Actors::RaceLogicCore* core = C_GameApp::GetInstance()->GetRaceBookLayer()->GetAmaxWorldLayer()->GetRaceLogicCore();
	Collision::C_CollisionFilter filter(0xffffffff, 0xffffffff, 0, 0, 0, PolyFlags::kbPerk, PolyFlags::kbWorld);
	alignas(16) U8 memory[1024 * sizeof(void*)];
	SharedPhysics::C_SafeStack<true> stack(memory, 1024);
	Collision::C_Ray ray;
	ray.InitialiseRay(from.H(), (from + direction * range).H(), &filter);
	core->GetPhysicsScene()->DoRayTrace(ray, stack);
	return ray.m_result.Hit() ? Length(V3(ray.m_result.HitPoint()) - from) : range;
}

void C_FreedomMod::Sound(const int vehicle, const E_PICKUP_TYPE type, const Maths::HMat43& at, const bool hit)
{
	const U32 id = C_PickupsManager::Instance().AllocateUniqueId(vehicle);
	if (hit)
	{
		C_VehicleLogicMsg_HitByPerkMsg message(type, 0, vehicle, vehicle, id, id, -1, 0);
		Audio::InterfaceController::Get().SendMessageToSubsystem(C_GameAudioLayer::ePickupSubsystem, PickUpSubsystem::E_PickUpSubsystem_Hit, 0, &message);
	}
	else
	{
		C_VehicleLogicMsg_FiredPerkMsg message(type, 0, vehicle, id, at, 1, false, E_PICKUP_SUB_TYPE_NORMAL, false, 1);
		Audio::InterfaceController::Get().SendMessageToSubsystem(C_GameAudioLayer::ePickupSubsystem, PickUpSubsystem::E_PickUpSubsystem_Fire, 0, &message);
	}
}

// A gun shoots where it is told, forwards if not told. The original mine is dropped behind unless told, and
// computer drivers still ask for it that way.
bool C_FreedomMod::Backwards(const int vehicle, const E_PICKUP_TYPE type, const bool back, const bool front)
{
	return type == E_PICKUP_TYPE_BOMB && !Car(vehicle)->IsFocusVehicle() ? !front : back;
}

bool C_FreedomMod::Fire(const int vehicle, const E_PICKUP_TYPE type, const bool backwards)
{
	if (!Active())
		return false;
	m_Cars.resize(Layer()->GetNumVehicles());
	switch (type)
	{
	case E_PICKUP_TYPE_SHUNT:
		PrepareLaunch(vehicle);
		return true;
	case E_PICKUP_TYPE_SHOCK:
		CallStrike(vehicle);
		return true;
	case E_PICKUP_TYPE_BOMB:
	{
		Rail rail = { vehicle, backwards, RailCharge(), false };
		m_Rails.push_back(rail);
		const Heard heard = Listen(Body(vehicle).at, 14.f);
		FreedomModSound::Once(FreedomModSound::Shot_RailCharge, heard.left, heard.right, heard.cut);
		return true;
	}
	case E_PICKUP_TYPE_BLINDFIRE:
	{
		for (Gun& g : m_Guns)
			if (g.vehicle == vehicle)	// more rounds for the one that is firing
			{
				g.left = GunSeconds;
				g.backwards = backwards;
				return true;
			}
		Gun gun;
		gun.vehicle = vehicle; gun.backwards = backwards; gun.left = GunSeconds; gun.next = GunSpinUp; gun.rounds = 0;
		gun.hits.assign(Layer()->GetNumVehicles(), 0);
		m_Guns.push_back(gun);
		return true;
	}
	case E_PICKUP_TYPE_NITROUS:
		if (!backwards)
			m_Cars[vehicle].nitro = C_Game::GetInstance()->GetLevelState().mCars[vehicle].mPickupInfo.NitrousInfo().mDuration;
		return false;
	case E_PICKUP_TYPE_BARGE:
	{
		const RLPickupType* barge = RLDatabase::Instance().GetPickupType(E_PICKUP_TYPE_BARGE);
		const Emp emp = { vehicle, 0.f, ((const RLBargeBalancingData*)barge->mNormal->mBalancingData)->mRadius, 0.f };
		m_Emps.push_back(emp);
		return false;
	}
	default:
		return false;
	}
}

void C_FreedomMod::Shoot(const Rail& rail)
{
	if (!CanBeHit(rail.vehicle))
		return;
	const Frame me = Body(rail.vehicle);
	const V3 muzzle = RailMuzzle(RailMount(me, Roof(rail.vehicle), rail.backwards));
	int planned;
	const V3 direction = RailWay(rail.vehicle, rail.backwards, muzzle, planned);
	const float reach = WorldDistance(muzzle, direction, RailRange());	// through cars, until a wall
	const U32 id = C_PickupsManager::Instance().AllocateUniqueId(rail.vehicle);

	int through = 0, near_ = 0;
	for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
	{
		if (i == rail.vehicle || !CanBeHit(i) || VehiclesAreTeammates((S8)rail.vehicle, (S8)i))
			continue;
		const Frame body = Body(i);
		V3 on;	// where it goes in, or comes closest; also a car beside the gun, or across the beam with only its nose or tail
		const float gap = GapToBody(body, V3(Car(i)->GetExtents()), muzzle, direction, reach, on);
		if (gap > RailField)
			continue;
		const bool major = gap <= RailCore;
		through += major;
		near_ += !major;
		if (!Hit(i, rail.vehicle, E_PICKUP_TYPE_BOMB, major ? E_PICKUP_HIT_TYPE_MAJOR : E_PICKUP_HIT_TYPE_MINOR, major ? muzzle : on, id, major))
			continue;
		V3 apart = body.at - on;	// away from the beam, level
		apart = apart - direction * Dot(apart, direction);
		apart.y = 0.f;
		const V3 away = Length(apart) > 0.05f ? Unit(apart) : V3();
		// through the body: thrown along the beam, turned by where it went in. Beside it: pushed off it, the harder the closer.
		const float near01 = 1.f - 0.5f * (gap - RailCore) / (RailField - RailCore);
		if (major)
			Knock(i, direction * RailKnock + away * 3.f + V3(0, 4.5f, 0), on, 0.5f);
		else
			Knock(i, (away * RailFieldKnock + direction * 2.f) * near01 + V3(0, 1.6f, 0), body.at + (on - body.at) * 0.6f, 0.9f);
#ifndef CFG_GOLD
		if (getenv("BLUR_FREEDOM_TEST"))
			m_Knocked.push_back(Knocked{ i, 0.f, 0, body, V3(Car(i)->GetVelocity()), major });
#endif
	}
	// the gun kicks its own car the other way: a shot ahead holds it back, one behind drives it on
	Knock(rail.vehicle, direction * -(rail.backwards ? RailBoost : RailKick), me.at, 1.f);
#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST"))
		m_Knocked.push_back(Knocked{ rail.vehicle, 0.f, 0, me, V3(Car(rail.vehicle)->GetVelocity()), false });
#endif

#ifndef CFG_GOLD
	if (getenv("BLUR_FREEDOM_TEST"))
		Blur2PCAutomation::LogF("Freedom Mod: %.2f railgun of car %d %s: through %d, beside %d, %.0f m long, %.1f degrees up", Logic(0)->GetRLC()->GetRaceTime(), rail.vehicle, rail.backwards ? "backwards" : "forwards", through, near_, reach, asinf(direction.y) * 180.f / Pi);
#endif
	const V3 end = muzzle + direction * reach;
	Beam beam = { muzzle, end, V3(), 0.f, 1.25f, 0.f, false, true };
	m_Beams.push_back(beam);
	Particle flash = { end, V3(), V3(6.f, 3.6f, 1.2f), 0.f, 0.3f, 1.2f, 3.2f, 1.f, 0.f, 0.f, true };
	m_Particles.push_back(flash);
	for (int i = 0; i < 40; ++i)
		Spark(end, direction * Random(-14, 2) + V3(Random(-10, 10), Random(0, 12), Random(-10, 10)), V3(4.5f, 2.4f, 0.7f), 0.06f, Random(0.3f, 1.f));
	for (int i = 0; i < 8; ++i)
		Smoke(end, V3(Random(-2, 2), Random(1, 3), Random(-2, 2)), 0.35f, 0.3f, 1.5f, Random(0.8f, 1.6f), 0.35f);
	for (float d = 3.f; d < Maths::Min(reach, 400.f); d += 4.f)	// what the shot leaves in the air
		Smoke(muzzle + direction * d, V3(Random(-0.3f, 0.3f), 0.3f, Random(-0.3f, 0.3f)), 0.8f, 0.1f, 0.55f, Random(1.1f, 2.f), 0.14f);
	const Heard heard = Listen(muzzle, 45.f);
	FreedomModSound::Once(FreedomModSound::Shot_RailFire, heard.left, heard.right, heard.cut);
}

void C_FreedomMod::UpdateGun(Gun& gun, const float dt)
{
	gun.left -= dt;
	gun.next -= dt;
	if (!CanBeHit(gun.vehicle) || (gun.vehicle < (int)m_Cars.size() && m_Cars[gun.vehicle].jam > 0.f))	// an EMP stops it
		gun.left = 0.f;
	while (gun.next <= 0.f && gun.left > 0.f)
	{
		gun.next += 1.f / GunRate;
		++gun.rounds;
		const Frame me = Body(gun.vehicle);
		const V3 carried(Car(gun.vehicle)->GetVelocity());
		const float side = gun.backwards ? -1.f : 1.f;
		const V3 muzzle = GunMuzzle(GunMount(me, Roof(gun.vehicle), gun.backwards));
		// where the car points. Only up and down, which nobody can steer, it follows the road to a car in front of it.
		V3 direction = me.z * side;
		const V3 level = Unit(V3(direction.x, 0.f, direction.z));
		float nearest = GunRange;
		for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
		{
			const V3 way = Body(i).at - muzzle;
			const float along = Dot(way, level);
			if (i == gun.vehicle || along < 2.f || along > nearest || !CanBeHit(i) || fabsf(way.y) > 0.15f * along + 1.f || Length(V3(way.x, 0.f, way.z) - level * along) > 2.2f)
				continue;
			nearest = along;
			direction = Unit(level + V3(0, way.y / along, 0));
		}
		const float spread = tanf(GunSpread * 3.14159265f / 180.f);
		direction = Unit(direction + me.x * Random(-spread, spread) + me.y * Random(-spread, spread));
		float reach = WorldDistance(muzzle, direction, GunRange);
		int victim = -1;
		for (int i = 0; i < Layer()->GetNumVehicles(); ++i)
		{
			if (i == gun.vehicle || !CanBeHit(i))
				continue;
			V3 on;
			if (GapToBody(Body(i), V3(Car(i)->GetExtents()), muzzle, direction, reach, on) < 0.25f)
			{
				victim = i;
				reach = Dot(on - muzzle, direction);
			}
		}
		const V3 end = muzzle + direction * reach;
		const Tracer tracer = { muzzle, end, 0.f };
		m_Tracers.push_back(tracer);
		Particle flash = { muzzle, carried, V3(6.f, 3.6f, 1.3f), 0.f, 0.06f, 0.75f, 0.45f, 1.f, 0.f, 0.f, true };
		m_Particles.push_back(flash);
		Particle burst = { end, victim != -1 ? V3(Car(victim)->GetVelocity()) : V3(), V3(5.f, 2.8f, 0.9f), 0.f, 0.08f, 0.34f, 0.15f, reach < GunRange - 1.f ? 1.f : 0.f, 0.f, 0.f, true };
		m_Particles.push_back(burst);
		if (victim == -1 && reach < GunRange - 1.f)
			Smoke(end, V3(Random(-1, 1), Random(1, 4), Random(-1, 1)), 0.35f, 0.12f, 0.7f, Random(0.4f, 0.9f), 0.35f);
		if (gun.rounds % 3 == 0)
			Smoke(muzzle, carried * 0.8f + V3(0, 0.8f, 0), 0.6f, 0.1f, 0.5f, 0.5f, 0.18f);
		if (gun.rounds % 4 == 1 && !FreedomModSound::OwnGun())
			Sound(gun.vehicle, E_PICKUP_TYPE_BLINDFIRE, Car(gun.vehicle)->GetMatrix(), false);
		for (int i = 0; i < 6 && reach < GunRange - 1.f; ++i)
			Spark(end, V3(Random(-7, 7), Random(1, 8), Random(-7, 7)) + (victim != -1 ? V3(Car(victim)->GetVelocity()) : V3()), V3(3.f, 1.8f, 0.6f), 0.035f, Random(0.12f, 0.35f));
		if (victim != -1 && ++gun.hits[victim] % GunRoundsPerHit == 0)
#ifndef CFG_GOLD
		{
			if (getenv("BLUR_FREEDOM_TEST"))
				Blur2PCAutomation::LogF("Freedom Mod: %.2f minigun of car %d hits car %d, %.0f m", Logic(0)->GetRLC()->GetRaceTime(), gun.vehicle, victim, reach);
#endif
			Hit(victim, gun.vehicle, E_PICKUP_TYPE_BLINDFIRE, E_PICKUP_HIT_TYPE_MAJOR, muzzle, C_PickupsManager::Instance().AllocateUniqueId(gun.vehicle), gun.hits[victim] % (GunRoundsPerHit * 3) == 0);	// every third shakes the car
#ifndef CFG_GOLD
		}
#endif
	}
}

void C_FreedomMod::Explode(const V3& at, const float size, const float smoke)
{
	Particle flash = { at, V3(), V3(7.f, 5.f, 2.6f), 0.f, 0.14f, size * 0.9f, size * 1.3f, 1.f, 0.f, 0.f, true };
	m_Particles.push_back(flash);
	Ring ring = { at, 0.f, 0.35f, size * 2.6f, V3(0.9f, 0.75f, 0.55f) };
	m_Rings.push_back(ring);
	for (int i = 0; i < (int)(34 * (0.35f + 0.65f * smoke)); ++i)	// fire
	{
		const V3 way = Unit(V3(Random(-1, 1), Random(0.f, 1.2f), Random(-1, 1)));
		const float hot = Random(0.5f, 1.f);
		Particle fire = { at + way * (size * 0.2f), way * (size * Random(1.5f, 4.f)), V3(4.5f * hot, 1.7f * hot * hot, 0.35f * hot), 0.f, Random(0.35f, 0.95f), size * 0.3f, size * 0.75f, 0.9f, 3.f, 2.f, true };
		m_Particles.push_back(fire);
	}
	for (int i = 0; i < (int)(30 * smoke); ++i)
	{
		const V3 way = Unit(V3(Random(-1, 1), Random(0.f, 1.f), Random(-1, 1)));
		Smoke(at + way * (size * 0.3f), way * (size * Random(0.6f, 2.f)) + V3(0, 1.5f, 0), Random(0.1f, 0.3f), size * 0.3f, size * Random(0.8f, 1.25f), Random(1.4f, 3.f), 0.42f);
	}
	for (int i = 0; i < 40; ++i)
		Spark(at, V3(Random(-16, 16), Random(3, 17), Random(-16, 16)), V3(4.f, 2.f, 0.6f), 0.06f, Random(0.5f, 1.3f));
}

void C_FreedomMod::UpdateEmps(const float dt)
{
	for (size_t e = 0; e < m_Emps.size();)
	{
		Emp& emp = m_Emps[e];
		const V3 centre = Body(emp.vehicle).at;
		// strikes crowd at the start and thin out
		for (emp.next -= dt; emp.next <= 0.f && emp.age < 0.85f * EmpSeconds(); emp.next += 0.016f + 0.07f * emp.age)
		{
			Bolt bolt = { emp.vehicle, -1, V3(), 0.f, Random(0.1f, 0.24f), Random(0.6f, 1.f), (U32)Random(1, 60000) };
			const float luck = Random(0, 1);
			int near_[32], count = 0;
			for (int i = 0; i < Layer()->GetNumVehicles() && count < 32; ++i)
				if (i != emp.vehicle && CanBeHit(i) && Length(Body(i).at - centre) < emp.radius)
					near_[count++] = i;
			if (count && luck < 0.45f)
			{
				bolt.car = near_[Maths::Min((int)Random(0, (float)count), count - 1)];
				bolt.size = 1.3f;
			}
			else
			{
				const float angle = Random(0, 2.f * Pi), far_ = emp.radius * sqrtf(Random(0.05f, 1.f));
				bolt.to = centre + V3(cosf(angle) * far_, 0.f, sinf(angle) * far_);
				if (luck > 0.93f)
					bolt.to = bolt.to + V3(0, Random(9, 16), 0);
				else
				{
					bolt.to.y -= Maths::Clamp(Height(bolt.to), -1.5f, 4.f);
					for (int k = 0; k < 4; ++k)
						Spark(bolt.to + V3(0, 0.1f, 0), V3(Random(-4, 4), Random(1, 5), Random(-4, 4)), V3(1.f, 2.4f, 5.f), 0.035f, Random(0.15f, 0.4f));
				}
			}
			m_Bolts.push_back(bolt);
		}
		emp.age += dt;
		if (emp.age >= EmpSeconds()) m_Emps.erase(m_Emps.begin() + e);
		else ++e;
	}
}

void C_FreedomMod::Smoke(const V3& at, const V3& speed, const float grey, const float from, const float to, const float life, const float alpha)
{
	Particle p = { at, speed, V3(grey, grey, grey), 0.f, life, from, to, alpha, 1.8f, 0.8f, false };
	m_Particles.push_back(p);
}
void C_FreedomMod::Spark(const V3& at, const V3& speed, const V3& colour, const float size, const float life)
{
	Particle p = { at, speed, colour, 0.f, life, size, size * 0.4f, 1.f, 0.6f, -9.8f, true };
	m_Particles.push_back(p);
}

// ------------------------------------------------------------------ checks

#ifndef CFG_GOLD
// BLUR_FREEDOM_TEST="4 0 shock; 7 1 rail back": seconds into the race, car, weapon. Also logs
// every change of a car's health.
void C_FreedomMod::Test()
{
	static const char* script = getenv("BLUR_FREEDOM_TEST");
	if (!script)
		return;
	const float time = Logic(0)->GetRLC()->GetRaceTime();
	static std::vector<int> health;
	static float last = 0.f;
	if (time < last) { health.clear(); last = 0.f; }
	health.resize(Layer()->GetNumVehicles(), -1);
	for (int i = 0; i < (int)health.size(); ++i)
	{
		const int now = Logic(i)->GetCurrentHealth();
		if (now != health[i])
			Blur2PCAutomation::LogF("Freedom Mod: %.2f car %d health %d -> %d of %d, position %d", time, i, health[i], now, Logic(i)->GetMaxHealth(), Logic(i)->GetPositionInfo().mRacePosition);
		health[i] = now;
	}
	if ((int)(time / 10.f) != (int)(last / 10.f) && health.size() > 9)	// how far the leader is ahead
	{
		std::vector<float> places;
		for (int i = 0; i < (int)health.size(); ++i)
			places.push_back(Logic(i)->GetPositionInfo().mDistanceFromStart);
		std::sort(places.begin(), places.end());
		Blur2PCAutomation::LogF("Freedom Mod: %.0f leader %.3f, ahead of the 5th by %.3f, of the middle by %.3f, of car 0 by %.3f", time, places.back(), places.back() - places[places.size() - 5], places.back() - places[places.size() / 2], places.back() - Logic(0)->GetPositionInfo().mDistanceFromStart);
	}
	for (const char* at = script; at; at = strchr(at, ';') ? strchr(at, ';') + 1 : NULL)
	{
		float when; int car; char name[32] = {}, way[32] = {};
		// "6.8 0 brake", "6.8 0 left", "6.8 0 right": what a driver could do, 11 m/s2 for 1.5 s, or 9 m/s2 to a side for 0.8 s
		if (sscanf(at, "%f %d %31[a-z]", &when, &car, name) == 3 && car < (int)health.size() && (!strcmp(name, "brake") || !strcmp(name, "left") || !strcmp(name, "right")))
		{
			const bool brake = name[0] == 'b';
			if (time >= when && time < when + (brake ? 1.5f : 0.8f))
			{
				SharedPhysics::C_RigidBody& body = Car(car)->GetCollisionBody()->GetBody();
				const Frame f = Body(car);
				body.AddImpulse(((brake ? f.z * -11.f : f.x * (name[0] == 'l' ? -9.f : 9.f)) * ((time - last) * (float)body.Mass())).H());
			}
			continue;
		}
		if (sscanf(at, "%f %d %31[a-z] %31[a-z]", &when, &car, name, way) < 3 || when <= last || when > time || car >= (int)health.size())
			continue;
		const struct { const char* name; E_PICKUP_TYPE type; } names[] = { { "shunt", E_PICKUP_TYPE_SHUNT }, { "shock", E_PICKUP_TYPE_SHOCK }, { "barge", E_PICKUP_TYPE_BARGE }, { "rail", E_PICKUP_TYPE_BOMB }, { "shield", E_PICKUP_TYPE_SHIELD }, { "bolt", E_PICKUP_TYPE_BLINDFIRE }, { "nitro", E_PICKUP_TYPE_NITROUS } };
		if (!strcmp(name, "wide"))		// a missile at the car furthest off the nose, up to 60 degrees; "wide back" at one behind
		{
			const bool back = !strcmp(way, "back");
			float widest = 0.f;
			for (int i = 0; i < (int)health.size(); ++i)
			{
				const float off = OffView(car, i, 150.f);
				if (off < (back ? 180.f : 60.f) && off > (back ? 120.f : widest) && Sees(car, i)) { widest = off; m_Cars[car].target = i; }
			}
			if (widest > 0.f)
				PrepareLaunch(car);
		}
		if (!strcmp(name, "strike"))	// at car 0
		{
			CallStrike(car);
			m_Strikes.back().target = 0;
		}
		if (!strcmp(name, "hold"))	// "4 0 hold shunt" puts one on the car
			for (const auto& n : names)
				if (!strcmp(n.name, way))
				{
					Actors::C_GrantPickupMsg grant(car, n.type);
					Logic(car)->SendMessageToComponent(Components::E_IF_VehicleComponent_Pickups, &grant);
				}
		for (const auto& n : names)
			if (!strcmp(n.name, name) && Logic(car)->pPickupComponent)
			{
				Blur2PCAutomation::LogF("Freedom Mod: %.2f car %d fires %s %s", time, car, name, way);
				((Components::C_VehicleComponent_Pickups*)Logic(car)->pPickupComponent)->Blur2PCFire(n.type, !strcmp(way, "back"), !strcmp(way, "front"));
			}
	}
	last = time;
	// what a railgun shot did to the cars, a tenth, half a second and a second after it
	for (size_t i = 0; i < m_Knocked.size();)
	{
		Knocked& k = m_Knocked[i];
		k.age += C_GameApp::GetInstance()->GetTimeStep();
		const float steps[] = { 0.1f, 0.5f, 1.f };
		if (k.age >= steps[k.step])
		{
			const Frame now = Body(k.vehicle);
			const V3 change = V3(Car(k.vehicle)->GetVelocity()) - k.speed;
			Blur2PCAutomation::LogF("Freedom Mod: %.2f knock car %d%s after %.1f s: speed %+.1f along, %+.1f right of %.0f m/s, turned %.0f", time, k.vehicle, k.major ? " (through)" : "", steps[k.step], Dot(change, k.body.z), Dot(change, k.body.x), Length(k.speed), atan2f(Dot(now.z, k.body.x), Dot(now.z, k.body.z)) * 180.f / Pi);
			++k.step;
		}
		if (k.step > 2) m_Knocked.erase(m_Knocked.begin() + i); else ++i;
	}
}
#endif

// ------------------------------------------------------------------ every tick

void C_FreedomMod::Update(const float dt)
{
	if (!Active() || dt <= 0.f || !Layer())
		return;
	m_Time += dt;
	const int cars = Layer()->GetNumVehicles();
	m_Cars.resize(cars);
#ifndef CFG_GOLD
	Test();
#endif

	for (size_t i = 0; i < m_Rails.size();)
	{
		m_Rails[i].charge -= dt;
		if (m_Rails[i].charge <= 0.f && !m_Rails[i].fired)
		{
			m_Rails[i].fired = true;
			Shoot(m_Rails[i]);
		}
		if (m_Rails[i].charge > -RailCool) ++i;
		else m_Rails.erase(m_Rails.begin() + i);
	}
	for (size_t i = 0; i < m_Guns.size();)
	{
		UpdateGun(m_Guns[i], dt);
		if (m_Guns[i].left > 0.f) ++i;
		else m_Guns.erase(m_Guns.begin() + i);
	}

	// missiles are pickups still; we follow them and blow up where they end
	for (auto& item : m_Tracked)
		item.second.seen = false;
	ActivePickupList& list = C_PickupsManager::Instance().GetActivePickupList();
	for (ActivePickupList::Iterator it = list.Begin(); it != list.End(); it++)
	{
		C_PickupBase* pickup = it->GetValue();
		if (!pickup || pickup->GetType() != E_PICKUP_TYPE_SHUNT || pickup->GetSubType() == E_PICKUP_SUB_TYPE_DOUBLE_TAP || pickup->GetSubType() == E_PICKUP_SUB_TYPE_REVERSED_DOUBLE_TAP)
			continue;
		const Frame now = Read(pickup->GetMatrix());
		const bool known = m_Tracked.count(pickup->GetUid()) != 0;
		Tracked& t = m_Tracked[pickup->GetUid()];
		t.before = known ? t.now : now;
		t.now = now;
		t.seen = true;
		if (!known)
		{
			t.type = pickup->GetType(); t.subType = pickup->GetSubType(); t.firer = pickup->GetFiringIdx();
			t.age = t.trail = 0.f;
		}
		t.age += dt;
		if (t.type == E_PICKUP_TYPE_SHUNT && Lit(pickup->GetUid()))
		{
			const V3 step = t.now.at - t.before.at;
			const float length = Length(step);
			for (t.trail += length; t.trail > 0.7f; t.trail -= 0.7f)
				Smoke(t.now.at - Unit(step) * t.trail - t.now.z * 0.5f, V3(Random(-0.4f, 0.4f), 0.3f, Random(-0.4f, 0.4f)), 0.7f, 0.09f, 0.6f, Random(0.8f, 1.4f), 0.42f);
			Particle flame = { t.now.Point(0, 0, -0.6f), step * (1.f / dt), V3(5.f, 2.8f, 0.9f), 0.f, 0.05f, 0.16f, 0.07f, 1.f, 0.f, 0.f, true };
			m_Particles.push_back(flame);
		}
	}
	for (auto it = m_Tracked.begin(); it != m_Tracked.end();)
	{
		if (it->second.seen) { ++it; continue; }
		const Tracked t = it->second;
		const U32 id = it->first;
		it = m_Tracked.erase(it);
		if (t.type == E_PICKUP_TYPE_SHUNT)
		{
			m_Flights.erase(id);
			Explode(t.now.at, 1.8f);
			const Heard boom = Listen(t.now.at, 30.f);
			FreedomModSound::Once(FreedomModSound::Shot_Hit, boom.left, boom.right, boom.cut);
			Blast(t.now.at, MissileInner, MissileOuter, t.firer, t.type, id);
		}
	}
	if (m_Tracked.empty())
		m_AlreadyHit.clear();
	Seek(dt);
	UpdateMissiles(dt);
	UpdateStrikes(dt);
	UpdatePickups();
	Sounds(dt);

	for (int i = 0; i < cars; ++i)
	{
		CarState& car = m_Cars[i];
		car.nitro = Maths::Max(0.f, car.nitro - dt);
		car.jam = Maths::Max(0.f, car.jam - dt);
		const Frame me = Body(i);
		const V3 speed(Car(i)->GetVelocity());
		const Maths::HVec3 size = Car(i)->GetExtents();
		if (car.jam > 0.f && Random(0, 1) < 9.f * dt && CanBeHit(i))	// what is left of it crawls over the car
		{
			const Bolt bolt = { i, i, V3(Random(-1, 1), Random(-0.6f, 1), Random(-1, 1)), 0.f, Random(0.08f, 0.16f), -1.f, (U32)Random(1, 60000) };
			m_Bolts.push_back(bolt);
		}
		if (car.jam > 0.f && Random(0, 1) < 0.5f)
			Spark(me.Point(Random(-0.8f, 0.8f), size.Y() * 0.5f, Random(-1.5f, 1.8f)), speed + V3(Random(-2, 2), Random(1, 4), Random(-2, 2)), V3(0.8f, 1.6f, 4.f), 0.04f, Random(0.15f, 0.4f));
		// the EMP shield jams whoever comes close
		if (Logic(i)->mShieldTime > 0.f && CanBeHit(i))
		{
			for (int o = 0; o < cars; ++o)
			{
				if (o == i || m_Cars[o].jam > 0.f || Logic(o)->mShieldTime > 0.f || !CanBeHit(o) || VehiclesAreTeammates((S8)i, (S8)o))
					continue;
				if (Length(Body(o).at - me.at) < ShieldReach)
				{
					Jam(o, ShieldPause, 0.8f);
					Beam arc = { me.Point(0, 0.3f, 0), Body(o).at, V3(0.8f, 1.8f, 4.f), 0.f, 0.25f, 0.07f, true, false };
					m_Beams.push_back(arc);
				}
			}
		}
	}

	for (size_t i = 0; i < m_Particles.size();)
	{
		Particle& p = m_Particles[i];
		p.age += dt;
		if (p.age >= p.life) { p = m_Particles.back(); m_Particles.pop_back(); continue; }
		p.speed = p.speed * expf(-p.drag * dt);
		p.speed.y += p.rise * dt;
		p.at = p.at + p.speed * dt;
		++i;
	}
	const auto age = [dt](auto& all) { for (size_t i = 0; i < all.size();) { all[i].age += dt; if (all[i].age >= all[i].life) all.erase(all.begin() + i); else ++i; } };
	age(m_Beams);
	for (size_t i = 0; i < m_Tracers.size();)
		if ((m_Tracers[i].age += dt) * TracerSpeed() > Length(m_Tracers[i].to - m_Tracers[i].from) + 20.f) m_Tracers.erase(m_Tracers.begin() + i); else ++i;
	age(m_Rings);
	age(m_Bolts);
	UpdateEmps(dt);
	if (m_Particles.size() > 6000)	// a full grid firing at once
		m_Particles.erase(m_Particles.begin(), m_Particles.begin() + (m_Particles.size() - 6000));
}

} // namespace Game
