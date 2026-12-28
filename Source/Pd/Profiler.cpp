/*
 // Copyright (c) 2026 Timothy Schoen.
 // For information on usage and redistribution, and for a DISCLAIMER OF ALL
 // WARRANTIES, see the file, "LICENSE.txt," in this distribution.
 */

#include <juce_gui_basics/juce_gui_basics.h>

#include "Utility/Config.h"

#include "Profiler.h"
#include "Interface.h"

extern "C" {
int ugen_getsortno();
void ugen_setprofiler(void* x, void (*add)(void*, t_object*, int, int), void (*tick)(void*, t_int*));
}

namespace pd {

Profiler::Profiler(Instance* instance)
    : pd(instance)
{
    stop();
}

Profiler::~Profiler()
{
    pd->lockAudioThread();
    ugen_setprofiler(nullptr, nullptr, nullptr);
    pd->unlockAudioThread();
}

void Profiler::stop()
{
    pd->lockAudioThread();
    ugen_setprofiler(this, addObject, nullptr);
    pd->unlockAudioThread();
}

bool Profiler::measure()
{
    pd->lockAudioThread();
    ugen_setprofiler(this, addObject, tick);
    clearIfRebuilt();

    bool const isDSPOn = pd_getdspstate();
    if (isDSPOn && needsNewEntries)
        updateEntries();

    for (auto* entries : { &objects, &types }) {
        for (auto& entry : *entries)
            entry.load = 0.0;
    }

    auto const audioDuration = numTicks * sys_getblksize() / static_cast<double>(sys_getsr());
    for (auto& node : nodes) {
        auto const load = numTicks ? Time::highResolutionTicksToSeconds(node.time) / audioDuration : 0.0;
        if (node.objectEntry >= 0)
            objects[node.objectEntry].load += load;
        if (node.typeEntry >= 0)
            types[node.typeEntry].load += load;
        node.time = 0;
    }
    numTicks = 0;
    pd->unlockAudioThread();

    return isDSPOn;
}

void Profiler::clearIfRebuilt()
{
    if (sortNumber == ugen_getsortno() && nodes.not_empty())
        return;

    sortNumber = ugen_getsortno();
    nodes = { Node() };
    owners.clear();
    numTicks = 0;
    needsNewEntries = true;
}

void Profiler::addObject(void* profiler, t_object* object, int const onset, int const end)
{
    auto* self = static_cast<Profiler*>(profiler);
    auto& nodes = self->nodes;
    auto& owners = self->owners;
    self->clearIfRebuilt();
    if (end <= onset)
        return;

    auto const index = static_cast<int>(nodes.size());
    for (int i = index - 1; i > 0 && nodes[i].onset >= onset; i--) {
        if (!nodes[i].parent)
            nodes[i].parent = index;
    }
    nodes.add({ object, onset });

    owners.resize(end, 0);
    for (int i = onset; i < end; i++) {
        if (!owners[i])
            owners[i] = index;
    }
}

void Profiler::tick(void* profiler, t_int* chain)
{
    auto* self = static_cast<Profiler*>(profiler);
    self->clearIfRebuilt();

    auto start = Time::getHighResolutionTicks();
    for (auto* routine = chain; routine;) {
        auto const position = static_cast<size_t>(routine - chain);
        auto& node = self->nodes[position < self->owners.size() ? self->owners[position] : 0];
        routine = reinterpret_cast<t_perfroutine>(*routine)(routine);

        auto const end = Time::getHighResolutionTicks();
        node.time += end - start;
        start = end;
    }
    self->numTicks++;
}

void Profiler::updateEntries()
{
    needsNewEntries = false;
    objects.clear();
    types.clear();

    UnorderedMap<t_object*, String> patchNames;
    for (auto* patch = pd_getcanvaslist(); patch; patch = patch->gl_next) {
        for (auto* object = patch->gl_list; object; object = object->g_next)
            patchNames[reinterpret_cast<t_object*>(object)] = String::fromUTF8(patch->gl_name->s_name);
    }

    UnorderedMap<char const*, int> typeEntries;
    for (int i = static_cast<int>(nodes.size()) - 1; i > 0; i--) {
        auto& node = nodes[i];
        auto const& parent = nodes[node.parent];
        node.objectEntry = parent.objectEntry;
        node.typeEntry = parent.typeEntry;

        auto const* objectClass = pd_class(&node.object->te_g.g_pd);
        auto const* canvas = objectClass == canvas_class ? reinterpret_cast<t_canvas*>(node.object) : nullptr;
        bool const isSubpatch = canvas && !canvas_isabstraction(canvas);
        auto const* type = canvas ? canvas->gl_name->s_name : class_getname(objectClass);
        bool const isClone = !canvas && std::strcmp(type, "clone") == 0;

        auto const location = node.parent ? parent.path : patchNames[node.object];
        if (canvas || isClone)
            node.path = location + " / " + Interface::getObjectText(node.object).toString();

        if (node.objectEntry < 0 && !isSubpatch) {
            node.objectEntry = static_cast<int>(objects.size());
            objects.add({ Interface::getObjectText(node.object).toString(), 1, 0.0, { location } });
            for (int parent = i; parent; parent = nodes[parent].parent)
                objects.back().hierarchy.add(nodes[parent].object);
        }
        if (node.typeEntry < 0 && !isSubpatch && !isClone) {
            if (!typeEntries.contains(type)) {
                typeEntries[type] = static_cast<int>(types.size());
                auto const name = String::fromUTF8(type);
                types.add({ canvas ? name.upToLastOccurrenceOf(".pd", false, false) : name.replace(":gfx", "") });
            }
            node.typeEntry = typeEntries[type];
            types[node.typeEntry].count++;
            types[node.typeEntry].locations.addIfNotAlreadyThere(location);
        }
    }
}

}
