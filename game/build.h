#pragma once

#if defined(OPENGOTHIC_FORK_VERSION)
// Set by tools/release/make-release.sh for fork releases, e.g. "1.0.0+f714b813".
static const char* appBuild = "OpenGothic fork " OPENGOTHIC_FORK_VERSION;
#else
static const char* appBuild = "OpenGothic v1.0 dev";
#endif
