/*! \file Normalizer.h
    VTT -> plain-text transcript normalization (F2 squawk corpus).

    Byte-for-byte port of the retired squawk/normalize_vtt.py so the
    harvested corpus keeps one canonical transcript format across the
    migration (see Overlook tmp doc 31, phase 1 gate).
*/
#ifndef SQUAWKFEED_NORMALIZER_H
#define SQUAWKFEED_NORMALIZER_H

#include <Core/Core.h>

namespace SquawkFeed {

	// Convert one full .vtt document to normalized transcript text.
	// Output uses CRLF line endings deliberately: the Python original
	// ran through Windows text-mode writes, so every existing corpus
	// .txt is CRLF; parity requires the same bytes here.
	Upp::String NormalizeVtt(const Upp::String& vtt);

}

#endif