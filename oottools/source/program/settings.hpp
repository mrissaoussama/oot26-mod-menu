#pragma once

#include "lib.hpp"

/* Key=value settings in sd:/oottools/settings.txt. Loaded on the first menu open, saved on change. */
namespace oot::settings {

    void Load();
    void Save();
    bool Loaded();

    const char* Get(const char* key);
    void Set(const char* key, const char* value);

    int GetInt(const char* key, int fallback);
    void SetInt(const char* key, int value);
    float GetFloat(const char* key, float fallback);
    void SetFloat(const char* key, float value);

    /* Small text helpers shared with the watch parser. */
    bool ParseFloat(const char*& p, float& out);
    int FormatFloat(char* out, int size, float v);

}
