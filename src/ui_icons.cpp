#include "ui_widgets.h"
#include <cmath>

/* Vektor ikonlar: her biri cizgi/daire/dikdortgenden uretilir.
   Emoji veya font glifi KULLANILMAZ (spec). c = merkez, sz = kutu. */

namespace ui {

void icon(Icon id, ImVec2 c, float sz, ImU32 col, float th)
{
    if (id == IC_NONE) return;
    ImDrawList* d = ImGui::GetWindowDrawList();
    const float h = sz * 0.5f;
    const float L = c.x - h, T = c.y - h, R = c.x + h, B = c.y + h;

    switch (id) {
    case IC_CROSS: {
        d->AddCircle(c, h * 0.62f, col, 24, th);
        d->AddLine({ c.x - h, c.y }, { c.x - h * 0.82f, c.y }, col, th);
        d->AddLine({ c.x + h * 0.82f, c.y }, { c.x + h, c.y }, col, th);
        d->AddLine({ c.x, c.y - h }, { c.x, c.y - h * 0.82f }, col, th);
        d->AddLine({ c.x, c.y + h * 0.82f }, { c.x, c.y + h }, col, th);
        break;
    }
    case IC_BOX:
        d->AddRect({ L, T }, { R, B }, col, sz * 0.10f, 0, th);
        d->AddCircle(c, h * 0.26f, col, 16, th);
        break;
    case IC_TARGET:
        d->AddCircle(c, h, col, 28, th);
        d->AddCircle(c, h * 0.52f, col, 24, th);
        d->AddCircleFilled(c, h * 0.14f, col, 12);
        break;
    case IC_PERSON:
        d->AddCircle({ c.x, c.y - h * 0.38f }, h * 0.30f, col, 20, th);
        d->AddRect({ c.x - h * 0.58f, c.y + h * 0.04f },
                   { c.x + h * 0.58f, B }, col, h * 0.26f, 0, th);
        break;
    case IC_BOLT: {
        const ImVec2 p[6] = {
            { c.x + h * 0.14f, T },
            { c.x - h * 0.62f, c.y + h * 0.06f },
            { c.x - h * 0.06f, c.y + h * 0.06f },
            { c.x - h * 0.14f, B },
            { c.x + h * 0.62f, c.y - h * 0.06f },
            { c.x + h * 0.06f, c.y - h * 0.06f },
        };
        d->AddPolyline(p, 6, col, th, ImDrawFlags_Closed);
        break;
    }
    case IC_PIN:
        d->AddCircle({ c.x, c.y - h * 0.16f }, h * 0.46f, col, 24, th);
        d->AddLine({ c.x - h * 0.33f, c.y + h * 0.24f }, { c.x, B }, col, th);
        d->AddLine({ c.x + h * 0.33f, c.y + h * 0.24f }, { c.x, B }, col, th);
        break;
    case IC_LIST:
        d->AddLine({ L + h * 0.16f, c.y - h * 0.52f },
                   { R - h * 0.16f, c.y - h * 0.52f }, col, th);
        d->AddLine({ L + h * 0.16f, c.y }, { R - h * 0.16f, c.y }, col, th);
        d->AddLine({ L + h * 0.16f, c.y + h * 0.52f },
                   { R - h * 0.16f, c.y + h * 0.52f }, col, th);
        break;
    case IC_DISK:
        d->AddRect({ L, T }, { R, B }, col, sz * 0.08f, 0, th);
        d->AddRect({ c.x + h * 0.10f, T + h * 0.14f },
                   { R - h * 0.16f, c.y - h * 0.18f }, col, th * 0.7f, 0, th);
        d->AddRect({ L + h * 0.20f, c.y + h * 0.06f },
                   { R - h * 0.20f, B - h * 0.16f }, col, th * 0.7f, 0, th);
        break;
    case IC_LINES:
        d->AddLine({ L, c.y - h * 0.62f }, { R, c.y - h * 0.62f }, col, th);
        d->AddLine({ L, c.y - h * 0.21f }, { R, c.y - h * 0.21f }, col, th);
        d->AddLine({ L, c.y + h * 0.21f }, { R - h * 0.5f, c.y + h * 0.21f }, col, th);
        d->AddLine({ L, c.y + h * 0.62f }, { R - h * 0.9f, c.y + h * 0.62f }, col, th);
        break;
    case IC_TABLE:
        d->AddRect({ L, T }, { R, B }, col, sz * 0.08f, 0, th);
        d->AddLine({ c.x, T }, { c.x, B }, col, th);
        d->AddLine({ L, c.y }, { R, c.y }, col, th);
        break;
    case IC_BULLET:
        d->AddRect({ c.x - h * 0.40f, T + h * 0.16f },
                   { c.x + h * 0.40f, B - h * 0.16f },
                   col, h * 0.40f, 0, th);
        d->AddLine({ c.x - h * 0.40f, c.y + h * 0.24f },
                   { c.x + h * 0.40f, c.y + h * 0.24f }, col, th);
        break;
    case IC_PEN:
        d->AddLine({ L + h * 0.10f, B - h * 0.10f },
                   { R - h * 0.30f, T + h * 0.30f }, col, th);
        d->AddCircleFilled({ R - h * 0.16f, T + h * 0.16f }, h * 0.20f, col, 12);
        d->AddLine({ L + h * 0.10f, B - h * 0.10f },
                   { L + h * 0.10f, B - h * 0.62f }, col, th);
        d->AddLine({ L + h * 0.10f, B - h * 0.10f },
                   { L + h * 0.62f, B - h * 0.10f }, col, th);
        break;
    case IC_DOTS: {
        const float r = th * 0.75f > 1.f ? th * 0.75f : 1.f;
        d->AddCircleFilled({ c.x - h * 0.66f, c.y }, r, col, 12);
        d->AddCircleFilled({ c.x, c.y }, r, col, 12);
        d->AddCircleFilled({ c.x + h * 0.66f, c.y }, r, col, 12);
        break;
    }
    case IC_STAR: {
        ImVec2 p[10];
        for (int i = 0; i < 10; i++) {
            float a = -1.5707963f + (float)i * 0.62831853f;  /* PI/5 */
            float rr = (i & 1) ? h * 0.44f : h;
            p[i] = { c.x + cosf(a) * rr, c.y + sinf(a) * rr };
        }
        d->AddPolyline(p, 10, col, th, ImDrawFlags_Closed);
        break;
    }
    case IC_GEAR: {
        /* disli: ic halka + 8 dis (4 cizgi cift taraflı) */
        d->AddCircle(c, h * 0.52f, col, 28, th);
        d->AddCircle(c, h * 0.20f, col, 20, th);
        for (int i = 0; i < 4; i++) {
            float a = (float)i * 0.7853982f;   /* PI/4 */
            float dx = cosf(a) * h * 0.92f, dy = sinf(a) * h * 0.92f;
            d->AddLine({ c.x - dx, c.y - dy }, { c.x + dx, c.y + dy }, col, th);
        }
        break;
    }
    case IC_LOGO: {
        d->AddLine({ L + h * 0.14f, T + h * 0.14f },
                   { R - h * 0.14f, T + h * 0.14f }, col, th);
        d->AddLine({ R - h * 0.14f, T + h * 0.14f },
                   { L + h * 0.14f, B - h * 0.14f }, col, th);
        d->AddLine({ L + h * 0.14f, B - h * 0.14f },
                   { R - h * 0.14f, B - h * 0.14f }, col, th);
        break;
    }
    case IC_BULL: {
        /* monokrom boga basi: boynuzlar + kafa silueti */
        const float k = sz / 28.f;
        ImVec2 pts[10] = {
            { c.x - 13.f * k, c.y - 13.f * k },
            { c.x - 5.f * k, c.y - 9.f * k },
            { c.x,             c.y - 8.f * k },
            { c.x + 5.f * k,  c.y - 9.f * k },
            { c.x + 13.f * k, c.y - 13.f * k },
            { c.x + 9.f * k,  c.y - 3.f * k },
            { c.x + 6.f * k,  c.y + 5.f * k },
            { c.x + 3.f * k,  c.y + 10.f * k },
            { c.x - 3.f * k,  c.y + 10.f * k },
            { c.x - 6.f * k,  c.y + 5.f * k },
        };
        d->AddPolyline(pts, 10, col, th, ImDrawFlags_Closed);
        d->AddLine({ c.x - 9.f * k, c.y - 3.f * k },
                   { c.x - 5.f * k, c.y + 5.f * k }, col, th);
        d->AddLine({ c.x + 9.f * k, c.y - 3.f * k },
                   { c.x + 5.f * k, c.y + 5.f * k }, col, th);
        d->AddCircleFilled({ c.x - 3.f * k, c.y + 1.f * k }, 1.1f * k, col, 8);
        d->AddCircleFilled({ c.x + 3.f * k, c.y + 1.f * k }, 1.1f * k, col, 8);
        break;
    }
    default:
        break;
    }
}

} /* namespace ui */
