// Crysis Coop: the build id (Docs/VERSIONING.md) in a file of its own, the only
// one compiled again when the commit changes
#include "build_id.h"

const char* CoopBuildId()
{
	return COOP_BUILD_ID;
}
