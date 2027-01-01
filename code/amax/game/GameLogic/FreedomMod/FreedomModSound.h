#ifndef GAMELOGIC_FREEDOMSOUND_H
#define GAMELOGIC_FREEDOMSOUND_H

// [Blur2PC] The missile's sounds. The game's data has none, so they are generated while
// they play and added to the audio engine's output. A file sounds\railgun.wav
// (16 bit) beside the game is played for the railgun instead: its loudest onset is the shot, what
// comes before it the charging. sounds\a10.wav is the airstrike, from the call on: the first round lands at
// C_FreedomMod::StrikeLands. sounds\minigun.wav: the gun
// spins up from 0.1 s, fires from 0.58 s, and runs down in its last 1.55 s. sounds\missile.wav: a motor from its ignition, steady from 0.6 to 2 s.
// sounds\explosion.wav: a missile's hit. The game thread describes what
// can be heard each tick; the output thread fades from one description to the next.
namespace Game
{
	namespace FreedomModSound
	{
		struct Motor	// a rocket motor, as the listener hears it
		{
			U32		id;
			float	left, right;	// loudness
			float	cut;			// Hz: air and distance take the highs
			float	pitch;			// doppler
		};
		struct Strike { U32 id; float at, left, right, cut; };	// at: seconds since it was called
		struct Burst { int vehicle; float left, right, cut; };
		struct Scene
		{
			enum { Motors = 8, Strikes = 3, Guns = 4 };
			float	volume;			// the player's effects volume, 0 to 1
			float	music;			// that of the music in the race, 0 without any
			bool	seeking;		// a missile is ready and sees a target
			float	lock;			// 0 to 1: beeps, faster and faster; 1: the steady tone
			float	lockAge;		// seconds of steady tone
			bool	denied;			// fired without a lock
			float	incoming;		// 0: nothing; up to 1: a missile after the player is about to hit
			int		motors;
			Motor	motor[Motors];
			int		strikes;
			Strike	strike[Strikes];
			int		guns;			// that are firing
			Burst	gun[Guns];
		};
		void Play(const Scene& scene);	// falls silent by itself when no longer called, as when paused
		enum Shot
		{
			Shot_Boom,
			Shot_Hit,			// a missile's: its recording, else the airstrike's rounds as they land over the boom, else the boom
			Shot_Gas,			// throws a missile out
			Shot_RailCharge,	// lasts C_FreedomMod::RailCharge
			Shot_RailFire,
			Shot_Inbound,		// the answer to the player's call for an airstrike, sounds\strike_inbound.wav; nothing without it
		};
		void Once(const Shot shot, const float left, const float right, const float cut);
		void Silence();
		bool OwnGun();		// whether there is a recording for the minigun
	}
}

#endif
