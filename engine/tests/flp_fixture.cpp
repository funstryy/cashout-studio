// Writes a tiny valid FL Studio project for testing the import path.
//
// Built only for tests, never installed. It uses the same reused LYNX writer
// that the reader is tested against, so the fixture is a real project rather
// than hand-assembled bytes.
//
// Usage: flp_fixture output.flp
#include <cstdint>
#include <fstream>
#include <string>

#include "flp/FlpWrite.h"

int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;

    flp::Project project;
    project.tempo = 120.0;
    project.beatsPerBar = 4;
    project.beatUnit = 4;
    project.version = "26.1.7.5654";
    project.versionNumber = flp::parseVersionNumber(project.version);
    project.header.channelCount = 2;
    project.header.ppq = 96;

    for (int i = 0; i < 2; ++i)
    {
        flp::Channel channel;
        channel.index = i;
        channel.type = flp::ChannelType::sampler;
        channel.name = i == 0 ? "Kick" : "Snare";
        // Optional sample so the import path can be tested with real audio:
        // flp_fixture output.flp [sample.wav]
        if (argc > 2 && i == 0)
            channel.samplePath = argv[2];
        channel.volume = 10000;
        channel.pan = 6400;
        project.channels.push_back(channel);
    }

    flp::Pattern pattern;
    pattern.index = 1;
    pattern.name = "Beat";
    for (int i = 0; i < 8; ++i)
    {
        flp::Note note;
        note.position = (std::uint32_t) (i * 48);
        note.length = 24;
        note.channel = (std::uint16_t) (i % 2);
        note.key = i % 2 == 0 ? 60 : 62;
        note.velocity = 100;
        pattern.notes.push_back(note);
    }
    project.patterns.push_back(pattern);

    flp::Arrangement arrangement;
    arrangement.index = 0;
    arrangement.name = "Arrangement";
    flp::PlaylistTrackInfo track;
    track.index = 0;
    track.name = "Drums";
    arrangement.tracks.push_back(track);
    flp::PlaylistItem item;
    item.position = 0;
    item.length = 384;
    item.track = 0;
    item.kind = flp::PlaylistItem::Kind::pattern;
    item.index = 1;
    arrangement.items.push_back(item);
    project.arrangements.push_back(arrangement);

    const auto bytes = flp::writeProject(project);
    std::ofstream out(argv[1], std::ios::binary);
    out.write((const char*) bytes.data(), (std::streamsize) bytes.size());
    return out ? 0 : 1;
}
