/*
 // Copyright (c) 2026 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */
#pragma once

#include "Instance.h"

namespace pd {

// Measures how much of the CPU each object in the DSP chain uses
class Profiler final {
public:
    struct Entry {
        String name;
        int count = 0;
        double load = 0.0; // Fraction of the time there is to compute the audio
        StringArray locations;
        SmallArray<void*> hierarchy; // The object, followed by the subpatches around it. Empty when grouping by type
    };

    explicit Profiler(Instance* instance);
    ~Profiler();

    // Starts measuring, and updates the entries with the load since the last call. Returns false if DSP is off
    bool measure();
    void stop();

    // Only for the message thread. Objects inside a clone or abstraction count towards it, but clones are split up when grouping by type
    HeapArray<Entry> objects, types;

private:
    // Objects inside a subpatch come before the subpatch itself
    struct Node {
        t_object* object = nullptr;
        int onset = 0, parent = 0;
        int objectEntry = -1, typeEntry = -1;
        int64 time = 0;
        String path; // Location of the objects inside
    };

    static void addObject(void* profiler, t_object* object, int onset, int end);
    static void tick(void* profiler, t_int* chain);
    void clearIfRebuilt();
    void updateEntries();

    Instance* pd;
    HeapArray<Node> nodes; // The first one is for everything between objects
    HeapArray<int> owners; // Node of each element in the DSP chain
    int sortNumber = 0;
    int numTicks = 0;
    bool needsNewEntries = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Profiler)
};

}
