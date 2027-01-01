#ifndef GAMELOGIC_FREEDOMICONS_H
#define GAMELOGIC_FREEDOMICONS_H

// [Blur2PC] The weapons' icons, see FreedomModIcons.cpp.
#include <vector>

namespace Game
{
	namespace FreedomModIcons
	{
		enum E_Icon { Icon_Missile, Icon_Railgun, Icon_Airstrike, Icon_Emp, Icon_Minigun, Icon_Nitro, Icon_Shield, Icon_Count };
		// The strip of tiles with our icons, 128 wide, 96 for each row, blue first; empty until the user interface has loaded its own.
		const std::vector<U32>& Strip();
		int Row(const E_Icon icon);
	}
}

#endif
