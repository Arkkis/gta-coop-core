// modelfile.h -- a model file the game's loader cannot open.
//
// The loaders of data/default.dat's MODELFILE and HIERFILE lines and of the marker models read from the opened file without a look at
// whether it opened: a file that is missing or held by another program is read through a null pointer. Here the log names the file. The
// game cannot go on without its own ones (the wheels, the markers: it crashes at the first use of the model), so for those a window says
// which file it is and the game ends. For any other, a line a mod added, the loader gets an empty stream: it finds no model in it and goes on.
#pragma once
#include <stdint.h>

struct ModelFileSites {
	uintptr_t atomic, clump, marker;	// the calls to RwStreamOpen of the loaders: of a MODELFILE, a HIERFILE and a marker model
	uintptr_t streamOpen;	// RwStreamOpen itself
};
// `needed`: the names, without folder or ending, of the models the game's own default.dat loads; a nullptr ends them
void ModelFileHooks(const ModelFileSites &sites, const char *const *needed);
