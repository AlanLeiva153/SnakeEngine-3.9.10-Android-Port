// Lo poco que el port necesita saber del motor (se compila con las opciones del motor).
#include "states/PlayState.hpp"
#include "backend/savedata/ClientPrefs.hpp"

// Acceso a PlayState::paused (privado) sin tocar el motor: instanciacion explicita de plantilla.
namespace {
struct PausedTag { typedef bool PlayState::*type; friend type portGet(PausedTag); };
template <typename Tag, typename Tag::type M> struct Rob { friend typename Tag::type portGet(Tag) { return M; } };
template struct Rob<PausedTag, &PlayState::paused>;
}

extern "C" bool PortGlue_InGameplay(void)
{
	PlayState* ps = PlayState::instance;
	return ps != nullptr && !(ps->*portGet(PausedTag()));
}

extern "C" u32 PortGlue_LaneKey(int lane)
{
	static const u32 defaults[4] = {KEY_DLEFT, KEY_DDOWN, KEY_DUP, KEY_DRIGHT};
	if (lane < 0 || lane > 3) return 0;
	u32 k = ClientPrefs::noteKeys[lane][0];
	return k ? k : defaults[lane];
}
