// Turns an FL Studio project into a neutral JSON document for Cashout.
//
// The parsing is the reused LYNX-SHARE reader (third_party/lynx_flp): one
// FLP implementation, already exercised by its own tests, rather than a
// second hand-written parser that would disagree with it. Everything in
// this file is Cashout's: the JSON shape, the field selection and the error
// handling. It knows nothing about Cashout's project model - the backend
// maps this document into a project - so the two stay independently
// testable.
//
// The document is intentionally lossless where it is cheap: raw FL values
// (0..12800 volumes, pan around 6400) are kept as numbers and the semantic
// conversion happens in one place, in the mapper. Guessing here would bury
// the approximation inside the parser.
#include "flp_import.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "flp/Flp.h"

namespace
{
std::string quoted (const std::string& text)
{
    std::ostringstream out;
    out << '"';
    for (const unsigned char c : text)
    {
        switch (c)
        {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (c < 0x20)
                {
                    const char* hex = "0123456789abcdef";
                    out << "\\u00" << hex[(c >> 4) & 0xF] << hex[c & 0xF];
                }
                else
                {
                    out << static_cast<char> (c);
                }
        }
    }
    out << '"';
    return out.str();
}

std::string colour (std::uint32_t value)
{
    // 0 = "no stored colour" in FL's model; the mapper treats it as absent.
    return std::to_string (value);
}

void fail (char* error, int size, const std::string& message)
{
    if (error == nullptr || size <= 0)
        return;
    std::snprintf (error, static_cast<std::size_t> (size), "%s", message.c_str());
}

// JSON has no NaN/Infinity. FL leaves fields that do not apply to a clip
// (an audio offset on a pattern clip, for instance) unset, so they arrive as
// NaN - written as null, which the mapper reads as "not applicable".
std::string numberOrNull (double value)
{
    return std::isfinite (value) ? std::to_string (value) : std::string ("null");
}
} // namespace

extern "C" int cashout_flp_export_json (const char* flpPath, const char* outPath, char* error, int errorSize)
{
    try
    {
        if (flpPath == nullptr || outPath == nullptr)
        {
            fail (error, errorSize, "flp path and output path are required");
            return 1;
        }

        std::ifstream in (flpPath, std::ios::binary);
        if (! in)
        {
            fail (error, errorSize, std::string ("cannot open ") + flpPath);
            return 1;
        }
        const std::vector<std::uint8_t> bytes { std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>() };
        if (bytes.empty())
        {
            fail (error, errorSize, "the file is empty");
            return 1;
        }

        const flp::Project project = flp::parseProject (bytes);

        std::ostringstream j;
        j << "{\"format\":\"cashout-flp-1\""
          << ",\"version\":" << quoted (project.version)
          << ",\"tempo\":" << (std::isfinite (project.tempo) ? project.tempo : 120.0)
          << ",\"beatsPerBar\":" << project.beatsPerBar
          << ",\"beatUnit\":" << project.beatUnit
          << ",\"ppq\":" << project.header.ppq
          << ",\"swing\":" << project.swing
          << ",\"currentPattern\":" << project.currentPattern
          << ",\"songMode\":" << project.songMode
          << ",\"title\":" << quoted (project.title)
          << ",\"artist\":" << quoted (project.artist)
          << ",\"genre\":" << quoted (project.genre);

        // ── channels ─────────────────────────────────────────────────────
        j << ",\"channels\":[";
        for (std::size_t i = 0; i < project.channels.size(); ++i)
        {
            const auto& c = project.channels[i];
            if (i) j << ',';
            j << "{\"index\":" << c.index
              << ",\"name\":" << quoted (c.name)
              << ",\"type\":" << static_cast<int> (c.type)
              << ",\"plugin\":" << quoted (c.pluginName)
              << ",\"samplePath\":" << quoted (c.samplePath)
              << ",\"mixerTrack\":" << c.mixerTrack
              << ",\"enabled\":" << (c.enabled ? "true" : "false")
              << ",\"volume\":" << c.volume
              << ",\"pan\":" << c.pan
              << ",\"pitchCents\":" << c.pitchCents
              << ",\"color\":" << colour (c.colour) << '}';
        }
        j << ']';

        // ── patterns and notes ───────────────────────────────────────────
        j << ",\"patterns\":[";
        for (std::size_t i = 0; i < project.patterns.size(); ++i)
        {
            const auto& p = project.patterns[i];
            if (i) j << ',';
            j << "{\"index\":" << p.index
              << ",\"name\":" << quoted (p.name)
              << ",\"color\":" << (p.colour ? std::to_string (*p.colour) : "null")
              << ",\"notes\":[";
            for (std::size_t n = 0; n < p.notes.size(); ++n)
            {
                const auto& note = p.notes[n];
                if (n) j << ',';
                j << "{\"position\":" << note.position
                  << ",\"length\":" << note.length
                  << ",\"channel\":" << note.channel
                  << ",\"key\":" << note.key
                  << ",\"velocity\":" << static_cast<int> (note.velocity)
                  << ",\"pan\":" << static_cast<int> (note.pan)
                  << ",\"finePitch\":" << static_cast<int> (note.finePitch)
                  << ",\"group\":" << note.group
                  << ",\"muted\":" << (note.muted() ? "true" : "false")
                  << ",\"porta\":" << (note.porta() ? "true" : "false")
                  << ",\"slide\":" << (note.slide() ? "true" : "false") << '}';
            }
            j << "]}";
        }
        j << ']';

        // ── arrangements ─────────────────────────────────────────────────
        j << ",\"arrangements\":[";
        for (std::size_t a = 0; a < project.arrangements.size(); ++a)
        {
            const auto& arrangement = project.arrangements[a];
            if (a) j << ',';
            j << "{\"index\":" << arrangement.index
              << ",\"name\":" << quoted (arrangement.name)
              << ",\"tracks\":[";
            for (std::size_t t = 0; t < arrangement.tracks.size(); ++t)
            {
                const auto& track = arrangement.tracks[t];
                if (t) j << ',';
                j << "{\"index\":" << track.index
                  << ",\"name\":" << quoted (track.name)
                  << ",\"enabled\":" << (track.enabled ? "true" : "false")
                  << ",\"color\":" << colour (track.colour)
                  << ",\"mixerTrack\":" << track.mixerTrack
                  << ",\"channel\":" << track.channel << '}';
            }
            j << "],\"items\":[";
            for (std::size_t it = 0; it < arrangement.items.size(); ++it)
            {
                const auto& item = arrangement.items[it];
                if (it) j << ',';
                j << "{\"position\":" << item.position
                  << ",\"length\":" << item.length
                  << ",\"track\":" << item.track
                  << ",\"kind\":" << quoted (item.kind == flp::PlaylistItem::Kind::pattern ? "pattern" : "channel")
                  << ",\"index\":" << item.index
                  << ",\"muted\":" << (item.muted() ? "true" : "false")
                  << ",\"patternStart\":" << item.patternStartTick
                  << ",\"patternEnd\":" << item.patternEndTick
                  << ",\"startOffset\":" << numberOrNull (item.startOffset)
                  << ",\"endOffset\":" << numberOrNull (item.endOffset)
                  << ",\"fadeInMs\":" << numberOrNull (item.fadeInMs)
                  << ",\"fadeOutMs\":" << numberOrNull (item.fadeOutMs)
                  << ",\"gain\":" << numberOrNull (item.gain)
                  << ",\"pitch\":" << numberOrNull (item.pitch)
                  << ",\"reversed\":" << (item.reversed ? "true" : "false")
                  << ",\"stretch\":" << numberOrNull (item.stretch) << '}';
            }
            j << "],\"markers\":[";
            for (std::size_t m = 0; m < arrangement.markers.size(); ++m)
            {
                const auto& marker = arrangement.markers[m];
                if (m) j << ',';
                j << "{\"position\":" << marker.position
                  << ",\"type\":" << marker.type
                  << ",\"numerator\":" << marker.numerator
                  << ",\"denominator\":" << marker.denominator
                  << ",\"name\":" << quoted (marker.name) << '}';
            }
            j << "]}";
        }
        j << ']';

        // ── mixer ────────────────────────────────────────────────────────
        j << ",\"mixer\":[";
        for (std::size_t m = 0; m < project.mixer.size(); ++m)
        {
            const auto& insert = project.mixer[m];
            if (m) j << ',';
            j << "{\"index\":" << insert.index
              << ",\"name\":" << quoted (insert.name)
              << ",\"enabled\":" << ((insert.flags & 0x08) != 0 ? "true" : "false")
              << ",\"solo\":" << ((insert.flags & 0x1000) != 0 ? "true" : "false")
              << ",\"color\":" << colour (insert.colour)
              << ",\"latencyMs\":" << numberOrNull (insert.latencyMs)
              << ",\"routes\":[";
            for (std::size_t r = 0; r < insert.routes.size(); ++r)
            {
                if (r) j << ',';
                j << insert.routes[r];
            }
            j << "]}";
        }
        j << ']';

        // Mixer volume/pan/sends and the rest: the raw control values, with
        // the FL control id broken into its track and parameter parts so the
        // mapper does not have to re-implement that decoding.
        j << ",\"mixerControls\":[";
        bool firstControl = true;
        for (const auto& control : project.controls)
        {
            if (! control.id.isMixer())
                continue;
            if (! firstControl) j << ',';
            firstControl = false;
            j << "{\"track\":" << control.id.track()
              << ",\"param\":" << control.id.param()
              << ",\"value\":" << control.value << '}';
        }
        j << ']';

        j << ",\"warnings\":[";
        for (std::size_t w = 0; w < project.warnings.size(); ++w)
        {
            if (w) j << ',';
            j << quoted (project.warnings[w]);
        }
        j << "]}";

        const std::string text = j.str();
        std::ofstream out (outPath, std::ios::binary | std::ios::trunc);
        if (! out)
        {
            fail (error, errorSize, std::string ("cannot write ") + outPath);
            return 1;
        }
        out.write (text.data(), static_cast<std::streamsize> (text.size()));
        if (! out)
        {
            fail (error, errorSize, "the output could not be written completely");
            return 1;
        }
        return 0;
    }
    catch (const std::exception& e)
    {
        fail (error, errorSize, e.what());
        return 1;
    }
    catch (...)
    {
        fail (error, errorSize, "unknown error while reading the FL Studio project");
        return 1;
    }
}
