#pragma once
#include "Chain.h"

namespace strip {
struct EditorCallbacks {
    void* context = nullptr;
    double (*get)(void*, uint32_t) = nullptr;
    bool (*edit)(void*, uint32_t, double, int) = nullptr;     // 0 value, 1 gesture begin, 2 gesture end
    void (*status)(void*, Status*) = nullptr;
    void (*autoEqCurve)(void*, float*) = nullptr;             // AutoEq::curvePoints values, in dB
    const char* (*autoEqError)(void*) = nullptr;              // why the Auto EQ is unavailable, or ""
};

class Editor {
public:
    virtual ~Editor() = default;
    virtual bool setParent(void* view) = 0;
    virtual void show(bool visible) = 0;
    virtual void* nativeView() const = 0;
    static Editor* create(EditorCallbacks callbacks);
    static constexpr uint32_t width = 1120, height = 780;
};
} // namespace strip
