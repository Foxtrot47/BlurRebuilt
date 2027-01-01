#include "stdafx.h"

// [Blur2PC] See FreedomMod.h: what the weapons are called. Every text of the user interface comes
// through C_TextStringID::C_Loc::FindText, which asks here. English only: other languages keep
// theirs. In these texts the old names are never anything else than the power-ups.
#include <string>
#include <vector>
#include <cwctype>

namespace UI { extern const WCHAR* (*g_Blur2PCText)(const char* name, const WCHAR* text, std::wstring& changed); }	// Loc.cpp

namespace Game
{

namespace
{
	// texts that say what a power-up does, written anew
	const struct { const char* name; const wchar_t* text; } Rewritten[] =
	{
		{ "CMN_HLP_POWERUPS_SHUNT",	L"Locks on to a car you can see, then climbs and dives on it. Look back to lock on to a car behind you." },
		{ "CMN_HLP_POWERUPS_MINE",	L"Charges for a second, then shoots straight through every car in its way. You have to aim it yourself." },
		{ "CMN_HLP_POWERUPS_SHOCK",	L"Calls an A-10 on the race leader. Red arrows show where its rounds will land." },
		{ "CMN_HLP_POWERUPS_BARGE",	L"Disables every car close to you for a few seconds." },
		{ "CMN_HLP_POWERUPS_BOLT",	L"A burst of rounds to where your car points. Hold it on a car to wear it down." },
		{ "CMN_HLP_POWERUPS_NITRO",	L"A burst of speed; fired backwards it slows you down to turn late." },
		{ "CMN_HLP_POWERUPS_SHIELD",	L"Protects you from attacks and collisions, and disables cars that come too close." },
		{ "HLP_RACE_4",		L"An Airstrike cannot reach you under a bridge or inside a tunnel." },
		{ "HLP_RACE_5",		L"A Railgun goes through every car in line. Wait until they are lined up." },
		{ "HLP_RACE_7",		L"A Shield stops Missiles, Railguns and Airstrikes alike." },
		{ "HLP_RACE_8",		L"An Airstrike goes for the race leader. If you lead, it goes for second place." },
		{ "HLP_RACE_13",	L"A Missile needs a lock. Keep your target in view until the tone is steady." },
		{ "HLP_RACE_14",	L"The Railgun also fires backwards. That drives you forwards." },
		{ "HLP_RACE_17",	L"Missiles climb before they dive. A bridge or a tunnel is good cover." },
		{ "MHLP_9",			L"The Missile locks on to one car and dives on it from above. Look back to lock on to a car behind you." },
		{ "MHLP_10",		L"The Minigun fires one long burst. It does not aim for you: point your car at the target." },
		{ "MHLP_11",		L"The EMP disables every car close to you. They lose speed and cannot use their Power-ups." },
		{ "MHLP_12",		L"The Railgun charges for a second, then shoots through every car in its way and throws it aside." },
		{ "MHLP_13",		L"The Airstrike calls an A-10 on the race leader and forces the cars in front to brake." },
		{ "MHLP_51",		L"Shred an opponent by keeping the Minigun on them for a whole burst." },
		{ "MHLP_60",		L"Red arrows across the road? Brake or steer out of them before the A-10 fires." },
		{ "MLHP_SS_4",		L"The Missile locks on to one car and dives on it from above. Look back to lock on to a car behind you." },
		{ "MLHP_SS_5",		L"The Minigun fires one long burst. It does not aim for you: point your car at the target." },
		{ "MLHP_SS_6",		L"The EMP disables every car close to you. They lose speed and cannot use their Power-ups." },
		{ "MLHP_SS_7",		L"The Railgun charges for a second, then shoots through every car in its way and throws it aside." },
		{ "MLHP_SS_8",		L"The Airstrike calls an A-10 on the race leader and forces the cars in front to brake." },
		{ "MLHP_SS_11",		L"Keep the Minigun on an opponent for a whole burst to cause Heavy Damage!" },
		{ "MLHP_SS_19",		L"Red arrows across the road? Brake or steer out of them before the A-10 fires." },
		{ "MP_BETA_SPLASHSCREEN_SHUNT",		L"Missile - Locks on to one car, climbs and dives on it." },
		{ "MP_BETA_SPLASHSCREEN_MINE",		L"Railgun - Charges up, then shoots through every car in its way." },
		{ "MP_BETA_SPLASHSCREEN_SHOCK",		L"Airstrike - Calls an A-10 on the driver in first position." },
		{ "MP_BETA_SPLASHSCREEN_BARGE",		L"EMP - Disables every car close to you." },
		{ "MP_BETA_SPLASHSCREEN_BLINDFIRE",	L"Minigun - One long burst to where your car points." },
		{ "ACH_STICKER_SHOCK_EVERY_DOME",		L"From a single Airstrike make every round count" },
		{ "ACH_STICKER_SHORT_SHOCK_EVERY_DOME",	L"Hit with every Airstrike" },
	};
	// Whole words, in any of the three ways to write them. First the longer ones.
	const struct { const wchar_t *from, *to; } Words[] =
	{
		{ L"Fully Bolted", L"Shredded" }, { L"Fully Bolt", L"Shred" }, { L"Shock fields", L"Airstrikes" }, { L"Shock domes", L"Airstrikes" }, { L"Shock dome", L"Airstrike" }, { L"Mine Lobber", L"Sharpshooter" },
		{ L"Shunted", L"Missile Hit" }, { L"Shunts", L"Missiles" }, { L"Shunt's", L"the Missile's" }, { L"Shunt", L"Missile" },
		{ L"Mines", L"Railguns" }, { L"Mine", L"Railgun" },
		{ L"Shocked", L"Airstrike Hit" }, { L"Shocks", L"Airstrikes" }, { L"Shock", L"Airstrike" },
		{ L"Barges", L"EMPs" }, { L"Barge", L"EMP" },
		{ L"Bolted", L"Minigun Hit" }, { L"Bolts", L"Miniguns" }, { L"Bolt", L"Minigun" },
	};

	bool Letter(const wchar_t c) { return iswalpha(c) != 0; }
	// Whether `word` stands at this place, and how: 1 as written, 2 all in capitals, 3 all small; 0 if not.
	int Stands(const std::wstring& text, const size_t at, const wchar_t* word)
	{
		const size_t length = wcslen(word);
		if (at + length > text.size() || (at > 0 && Letter(text[at - 1])) || (at + length < text.size() && Letter(text[at + length])))
			return 0;
		bool same = true, big = true, small_ = true;
		for (size_t i = 0; i < length; ++i)
		{
			same = same && text[at + i] == word[i];
			big = big && text[at + i] == (wchar_t)towupper(word[i]);
			small_ = small_ && text[at + i] == (wchar_t)towlower(word[i]);
		}
		return same ? 1 : big ? 2 : small_ ? 3 : 0;
	}

	const WCHAR* Name(const char* name, const WCHAR* text, std::wstring& changed)
	{
		if (!text || !*text)
			return text;
		if (name)
			for (const auto& r : Rewritten)
				if (!strcmp(name, r.name))
				{
					// only if it is the English text: the old one names the power-up in English or says what it did
					bool english = true;
					for (const WCHAR* c = text; *c; ++c)
						english = english && (*c < 0x80 || *c == 0x2013 || *c == 0x2019);
					bool word = false;
					for (const wchar_t* w : { L" the ", L" cars", L" a ", L" and ", L" to ", L" from ", L" with ", L" by ", L" will " })
						word = word || wcsstr(text, w);
					if (!english || !word)
						break;
					changed = r.text;
					return changed.c_str();
				}
		const std::wstring old = text;
		if (old == L"Shield" || old == L"SHIELD")
		{
			changed = old == L"Shield" ? L"EMP Shield" : L"EMP SHIELD";
			return changed.c_str();
		}
		changed.clear();
		bool any = false;
		for (size_t at = 0; at < old.size();)
		{
			bool found = false;
			for (const auto& word : Words)
			{
				const int how = Stands(old, at, word.from);
				if (!how)
					continue;
				std::wstring to = word.to;
				for (wchar_t& c : to)
					c = how == 2 ? (wchar_t)towupper(c) : how == 3 && to.compare(0, 3, L"EMP") ? (wchar_t)towlower(c) : c;
				// "a Barge" becomes "an EMP"
				const size_t end = changed.size();
				if (wcschr(L"AEaeIiOo", to[0]) && end >= 2 && changed[end - 1] == L' ' && (changed[end - 2] == L'a' || changed[end - 2] == L'A') && (end == 2 || !Letter(changed[end - 3])))
					changed.insert(end - 1, 1, L'n');
				changed += to;
				at += wcslen(word.from);
				found = any = true;
				break;
			}
			if (!found)
				changed += old[at++];
		}
		// "Mine %d cars" has become "Railgun %d cars": "Hit %d cars with Railgun"
		const size_t number = changed.find(L" %");
		if (any && number != std::wstring::npos)
		{
			const std::wstring weapon = changed.substr(0, number);
			std::wstring rest = changed.substr(number + 1);
			while (!rest.empty() && rest.back() == L' ')
				rest.pop_back();
			for (const wchar_t* w : { L"Missile", L"Reverse Missile", L"Railgun", L"Forward Railgun", L"Airstrike", L"EMP", L"Minigun" })
				for (const wchar_t* end : { L" cars", L" cars at once", L" incoming attacks", L" incoming Power-ups" })
					if (weapon == w && rest.find(L' ') != std::wstring::npos && rest.substr(rest.find(L' ')) == end)
					{
						changed = L"Hit " + rest + L" with " + weapon;
						return changed.c_str();
					}
		}
		return any ? changed.c_str() : text;
	}

	const bool g_Connected = (UI::g_Blur2PCText = &Name, true);
}

} // namespace Game
