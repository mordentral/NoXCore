# SDL 3.4.16 looks up every renderer, texture and window it's given in a table of the ones there are (its
# full check of a call's parameters): a lock taken and let go of and a hash lookup, some five thousand times
# a frame here, nearly always for the same few. This has each thread remember the ones it found last, until
# any object is made or destroyed. The check is as full as before: a destroyed one is still refused.
# Run as part of the FetchContent PATCH_COMMAND, in the SDL source directory.
set(file "src/SDL_utils.c")
file(READ "${file}" text)
string(FIND "${text}" "SDL_objects_changes" done)
if(done EQUAL -1)
    macro(nox_replace before after)
        string(FIND "${text}" "${before}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "sdl3_object_checks: the code it patches isn't in ${file} (a new SDL?)")
        endif()
        string(REPLACE "${before}" "${after}" text "${text}")
    endmacro()
    nox_replace([==[static SDL_HashTable *SDL_objects;
bool SDL_object_validation = true;
]==] [==[static SDL_HashTable *SDL_objects;
bool SDL_object_validation = true;

// nox: what each thread found last, good while SDL_objects_changes is what it was before the lookup
#if defined(_MSC_VER)
#define FOUND_THREAD_LOCAL __declspec(thread)
#else
#define FOUND_THREAD_LOCAL __thread
#endif
typedef struct FoundObject
{
    void *object;
    SDL_ObjectType type;
    int changes;
} FoundObject;
static FOUND_THREAD_LOCAL FoundObject SDL_found_objects[64];
static SDL_AtomicInt SDL_objects_changes; // counts objects made and destroyed
]==])
    nox_replace([==[    if (valid) {
        SDL_InsertIntoHashTable(SDL_objects, object, (void *)(uintptr_t)type, true);
    } else {
        SDL_RemoveFromHashTable(SDL_objects, object);
    }
}
]==] [==[    if (valid) {
        SDL_InsertIntoHashTable(SDL_objects, object, (void *)(uintptr_t)type, true);
    } else {
        SDL_RemoveFromHashTable(SDL_objects, object);
    }
    SDL_AtomicIncRef(&SDL_objects_changes);
}
]==])
    nox_replace([==[bool SDL_FindObject(void *object, SDL_ObjectType type)
{
    const void *object_type;
    if (!SDL_FindInHashTable(SDL_objects, object, &object_type)) {
        return false;
    }

    return (((SDL_ObjectType)(uintptr_t)object_type) == type);
}
]==] [==[bool SDL_FindObject(void *object, SDL_ObjectType type)
{
    FoundObject *last = &SDL_found_objects[((uintptr_t)object >> 4) % SDL_arraysize(SDL_found_objects)];
    const int changes = *(volatile const int *)&SDL_objects_changes.value;
    SDL_MemoryBarrierAcquire();
    if (last->object == object && last->type == type && last->changes == changes) {
        return true;
    }

    const void *object_type;
    if (!SDL_FindInHashTable(SDL_objects, object, &object_type)) {
        return false;
    }

    if ((SDL_ObjectType)(uintptr_t)object_type != type) {
        return false;
    }

    last->object = object;
    last->type = type;
    last->changes = changes;
    return true;
}
]==])
    nox_replace([==[        SDL_DestroyHashTable(SDL_objects);
        SDL_objects = NULL;
]==] [==[        SDL_DestroyHashTable(SDL_objects);
        SDL_objects = NULL;
        SDL_AtomicIncRef(&SDL_objects_changes);
]==])
    file(WRITE "${file}" "${text}")
endif()
