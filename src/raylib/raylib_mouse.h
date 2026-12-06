#pragma once
#include "raylib.h"
#include "headers.h"
#include "if/ifui.h"
#include "if/ifguid.h"
#include "mouse_capture.h"

class RaylibMouseUI : public IMouseUI
{
public:
    RaylibMouseUI() {}
    virtual ~RaylibMouseUI() {}

    // IUnk implementation
    virtual ulong IFCALL AddRef() { return 1; }
    virtual ulong IFCALL Release() { return 1; }
    virtual long IFCALL QueryInterface(const GUID& iid, void** ppv) {
        if (iid == ChIID_MouseUI) { *ppv = (void*)this; return 0; } // S_OK
        return -1; // E_NOINTERFACE
    }

    // IMouseUI implementation
    virtual bool IFCALL Enable(bool en) { return true; }
    virtual bool IFCALL GetMovement(POINT* pt) {
        long dx, dy;
        MouseCapture::ConsumeMovement(&dx, &dy);
        pt->x = dx;
        pt->y = dy;
        return true;
    }
    virtual uint IFCALL GetButton() { return MouseCapture::GetButtons(); }
};
