#ifndef GAMELOGIC_FREEDOMSOUND_H
#define GAMELOGIC_FREEDOMSOUND_H

// [Blur2PC] The missile's sounds. The game's data has none, so they are generated while
// they play and added to the audio engine's output. A file sounds\railgun.wav
// (16 bit) beside the game is played for the railgun instead: its loudest onset is the shot, what
// comes before it the charging. The game thread describes what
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
		struct Scene
		{
			enum { Motors = 8 };
			float	volume;			// the player's effects volume, 0 to 1
			bool	seeking;		// a missile is ready and sees a target
			float	lock;			// 0 to 1: beeps, faster and faster; 1: the steady tone
			float	lockAge;		// seconds of steady tone
			bool	denied;			// fired without a lock
			float	incoming;		// 0: nothing; up to 1: a missile after the player is about to hit
			int		motors;
			Motor	motor[Motors];
		};
		void Play(const Scene& scene);	// falls silent by itself when no longer called, as when paused
		enum Shot
		{
			Shot_Boom,
			Shot_Gas,			// throws a missile out
			Shot_RailCharge,	// lasts C_FreedomMod::RailCharge
			Shot_RailFire,
		};
		void Once(const Shot shot, const float left, const float right, const float cut);
		void Silence();
	}
}

#endif
