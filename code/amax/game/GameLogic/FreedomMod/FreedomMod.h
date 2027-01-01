#ifndef GAMELOGIC_FREEDOM_H
#define GAMELOGIC_FREEDOM_H

// [Blur2PC] Freedom Mod: weapons instead of the original power-ups.
//   shunt -> homing missile      mine  -> railgun         barge -> EMP blast
//   shock -> airstrike on the leader                     shield -> EMP shield
//   bolt  -> minigun
//   nitro -> blue flames out of the car's exhausts
// The power-ups keep their types, so collecting, targeting, scoring, shielding and
// the AI go on as before. Off in network races, which are played against cars
// that run the original rules. Debug variable Perks.FreedomMod.Enable.
#include <vector>
#include <map>
#include <GameLogic/RaceLogicCore/Database/RLDatabase.h>

namespace Game
{
	namespace FreedomModCommon { struct Heard; }
	class C_PickupBase;
	namespace FreedomModSound { struct Scene; }

	class C_FreedomMod
	{
	public:
		struct V3
		{
			float x, y, z;
			V3() : x(0), y(0), z(0) {}
			V3(float a, float b, float c) : x(a), y(b), z(c) {}
			explicit V3(const Maths::HVec3& v) { Maths::Store(v, (MathsStorage::Float3*)this); }
			V3 operator+(const V3& o) const { return V3(x + o.x, y + o.y, z + o.z); }
			V3 operator-(const V3& o) const { return V3(x - o.x, y - o.y, z - o.z); }
			V3 operator*(float s) const { return V3(x * s, y * s, z * s); }
			Maths::HVec3 H() const { return Maths::HVec3(x, y, z); }
		};
		struct Frame { V3 x, y, z, at; V3 Point(float a, float b, float c) const { return at + x * a + y * b + z * c; } };

		static C_FreedomMod&	Instance();
		static bool			Active();

		void	Clear();
		void	Update(const float dt);		// after the pickups of the tick
		struct Light { const F32* toClip; Maths::HVec3 eye, toSun; float sun[3], sky[3]; };
		void	RenderSolid(const Light& light);			// models, into the bound scene target
		void	RenderEffects(const Maths::HVec3& eye);		// smoke, fire, beams and arcs over it
		void	RenderFlash();
		void	RenderLock();								// the box around the missile's target, over the finished picture
		bool	Locking(const int vehicle) const { const View* view = Active() ? ViewOf(vehicle) : NULL; return view && view->target != -1; }

		// Whether a car may use a power-up now; a missile needs a lock.
		bool	CanFire(const int vehicle, const E_PICKUP_TYPE type, const bool backwards);
		static bool	Backwards(const int vehicle, const E_PICKUP_TYPE type, const bool back, const bool front);
		// A tick of a missile's flight, from its pickup. False when it ends, on a car (hit) or not (-1).
		bool	Fly(const U32 id, const int firer, const int target, const float dt, Maths::HMat43& matrix, int& hit);
		// A car uses a power-up. True if it was dealt with here.
		bool	Fire(const int vehicle, const E_PICKUP_TYPE type, const bool backwards);
		// The car a gun on this one points at, or -1.
		int		Aim(const int vehicle, const bool backwards, const float range, const float degrees) const;
		// Whether an effect of the original power-ups is replaced by one of ours.
		bool	Hides(const RLPickupSpecialFX* effects);
		// Whether the pickup on the track is drawn here instead of its model.
		bool	OwnPickup(const E_PICKUP_TYPE type) const;
		void	UpdatePickups();
		// Whether what a hidden effect does to the picture and the camera stays: the nitro's.
		bool	KeepsScreen(const RLPickupSpecialFX* effects) const;
		// A registered hit, before the original reaction. True if the reaction was dealt with here.
		bool	React(const int victim, const int firer, const E_PICKUP_TYPE type, const E_PICKUP_HIT_TYPE hit, const U32 id, const bool noPhysical);
		// Health points of a hit, from the points of one bar of the health display.
		int		Damage(const E_PICKUP_TYPE type, const E_PICKUP_HIT_TYPE hit, const int bar, const int original) const;
		static int		ExtraHealthBars() { return Active() ? 1 : 0; }
		static float	RailRange() { return 4000.f; }	// so until something is in the way
		int		RailLine(const int vehicle);
		// Which way the railgun shoots: where the car points, never turned to a side. Up and down, which nobody
		// can steer, it takes the height that goes through the most cars, and keeps off the road.
		V3		RailWay(const int vehicle, const bool backwards, const V3& muzzle, int& through) const;
		static float	StrikeMarks() { return 1.8f; }	// seconds from the call to the marks on the road,
		static float	StrikeLands() { return 4.05f; }	// to the first round,
		static float	StrikeSweep() { return 0.7f; }	// and from there to the last
		static float	StrikeClear() { return 7.f; }	// seconds for one alone
		static float	TracerSpeed() { return 240.f; }	// m/s, slow enough to be seen
		static float	RailCharge() { return 1.f; }	// seconds from the trigger to the shot

	private:
		C_FreedomMod();

		struct Particle { V3 at, speed, colour; float age, life, from, to, alpha, drag, rise; bool glow; };
		struct Beam { V3 from, to, colour; float age, life, width; bool coil, rail; };	// where they were shot, whatever the car does after
		struct Ring { V3 at; float age, life, radius; V3 colour; };
		// An EMP: lightning out of a cloud over the car, to cars, the ground and the sky.
		struct Emp { int vehicle; float age, radius, next; };
		struct Bolt { int from, car; V3 to; float age, life, size; U32 seed; };	// from a car's cloud (or its body: size < 0) to a car or a place
		struct Tracer { V3 from, to; float age; };
		struct OnTrack { E_PICKUP_TYPE type; V3 at; bool faint; };
		struct Gun { int vehicle; bool backwards; float left, next; int rounds; std::vector<int> hits; };
		struct Rail { int vehicle; bool backwards; float charge; bool fired; };
		struct Strike { int firer, target; U32 id; float age; bool marked; V3 way, across; float lift; std::vector<V3> ground, arrows; std::vector<bool> open; std::vector<int> hit; int landed; std::vector<float> flee; };
			// ground: along the strip; across: the side of the road it runs to; flee: the speed a car had when it saw the marks, less than 0 if too late
		struct Tracked { E_PICKUP_TYPE type; E_PICKUP_SUB_TYPE subType; int firer; Frame now, before; float age, trail; bool seen; };
		struct CarState { float nitro, jam;
			// the launcher: how far it is out, now and a tick ago; seconds since a missile left it
			float open, openBefore, launched, deck, roof, side;
			float aimX, aimZ;	// level direction to the target at launch, in the car's space
			bool launching;
			int target;
			CarState() : nitro(0), jam(0), open(0), openBefore(0), launched(1000), deck(-1000), roof(-1000), side(1), aimX(0), aimZ(1), launching(false), target(-1) {}
		};
		struct Flight { V3 at, speed, nose, side; float age, off; bool lit; };	// off: degrees of the target off the view at launch

		void	Test();
		struct View;
		void	Seek(const float dt);
		void	Sounds(const float dt);
		float	OffView(const int vehicle, const int other, const float range) const;
		bool	Sees(const int vehicle, const int other) const;
		bool	InView(const View& view, const int other) const;		// of that player, if only a corner of it
		int		Acquire(const int vehicle) const;
		void	PrepareLaunch(const int vehicle);
		void	UpdateMissiles(const float dt);
		float	Deck(const int vehicle);
		float	Roof(const int vehicle);
		float	Height(const V3& at) const;
		Frame	Cradle(const int vehicle, const Frame& body, const V3& size, const float open);
		bool	Lit(const U32 id) const;
		void	Shoot(const Rail& rail);
		int		StrikeTarget(const int vehicle) const;
		void	CallStrike(const int vehicle);
		void	MarkStrike(Strike& strike);
		static Frame	Plane(const Strike& strike, const float time);
		static V3		StrikePoint(const Strike& strike, const float along);
		void	FleeStrike(Strike& strike, const float dt);
		void	UpdateStrikes(const float dt);
		void	UpdateEmps(const float dt);
		static float	EmpSeconds() { return 1.1f; }
		void	StrikeSounds(FreedomModSound::Scene& scene) const;
		void	UpdateGun(Gun& gun, const float dt);
		void	Explode(const V3& at, const float size, const float smoke = 1.f);
		void	Blast(const V3& at, const float inner, const float outer, const int firer, const E_PICKUP_TYPE type, const U32 id);
		bool	Hit(const int victim, const int firer, const E_PICKUP_TYPE type, const E_PICKUP_HIT_TYPE hit, const V3& from, const U32 id, const bool physical);
		void	Knock(const int vehicle, const V3& change, const V3& at, const float keep);
		void	Jam(const int victim, const float seconds, const float slowdown);
		void	Sound(const int vehicle, const E_PICKUP_TYPE type, const Maths::HMat43& at, const bool hit);
		float	WorldDistance(const V3& from, const V3& direction, const float range) const;
		void	Smoke(const V3& at, const V3& speed, const float grey, const float from, const float to, const float life, const float alpha);
		void	Spark(const V3& at, const V3& speed, const V3& colour, const float size, const float life);
		float	Random(const float from, const float to);

		struct View		// a player's part of the screen, and what their missile is locked on to
		{
			int		vehicle;			// -1: nobody's
			V3		eye, right;			// where its last picture was seen from
			float	toClip[16];			// and how: row vector * matrix
			int		target;
			float	step, denied;		// growth of the lock a tick; seconds left to say no
			float	lock, age, lost;	// 0 to 1; seconds locked; seconds out of sight
			void	Unlock() { lock = age = lost = 0.f; }
		};
		enum { Views = 4 };
		View						m_Views[Views];
		static int	CurrentView();		// the one being drawn
		const View*	ViewOf(const int vehicle) const;	// NULL for computer drivers
		View*		ViewOf(const int vehicle) { return const_cast<View*>(static_cast<const C_FreedomMod*>(this)->ViewOf(vehicle)); }
		void		Seek(View& view, const float dt);
		FreedomModCommon::Heard	Listen(const V3& at, const float near_, int* by = NULL) const;	// by the player who hears it best
		std::map<U32, Flight>		m_Flights;
		std::vector<Particle>		m_Particles;
		std::vector<Beam>			m_Beams;
		std::vector<Ring>			m_Rings;
		std::vector<Emp>			m_Emps;
		std::vector<Bolt>			m_Bolts;
		std::vector<Gun>			m_Guns;
		std::vector<Tracer>			m_Tracers;
		std::vector<OnTrack>		m_OnTrack;
		std::vector<Rail>			m_Rails;
		std::vector<Strike>			m_Strikes;
		std::map<U32, Tracked>		m_Tracked;
		std::vector<CarState>		m_Cars;
		std::map<U32, std::vector<int> >	m_AlreadyHit;	// by a bomb or missile, before its blast
		std::vector<const RLPickupSpecialFX*>	m_Hidden, m_Screen;
		struct Knocked { int vehicle; float age; int step; Frame body; V3 speed; bool major; };	// for the checks
		std::vector<Knocked>		m_Knocked;
		float						m_Time;
		U32							m_Seed;
	};
}

#endif
