#pragma pack(push, 8)
#define ZCTL_MAGIC 0x5A43544Cu
#define ZCTL_VER   2u               /* v2: cheat.cpp alanlari eklendi */
#define ZCTL_NAME  L"Local\\zula_ctl"

enum : uint32_t {
    ZF_DRV_LOADED = 1u << 0,
    ZF_PID_VALID  = 1u << 1,
    ZF_OFFSETS_OK = 1u << 2,
    ZF_INJECTED   = 1u << 3,
    ZF_D3D_HOOKED = 1u << 4,       /* cheat.cpp: Present/Reset yamalandı */
    ZF_REQ_RESCAN = 1u << 8,
    ZF_REQ_EJECT  = 1u << 9,
    ZF_REQ_MENU   = 1u << 10,      /* menu ac/kapa istegi (halka uzerinden) */
};

struct Zctl {
    uint32_t magic, ver, flags;
    uint32_t pid, entityCount, resolvedFields, logHead;
    uint64_t acknexBase, viewAnchor;

    /* cheat.cpp tarafindan doldurulur (v2 eklentisi) */
    uint64_t pd3ddev;              /* ENGINE_VARS + 0xA9C -> IDirect3DDevice9* */
    uint32_t frameCount;           /* hk_Present her karede artirir */
    uint32_t typeOffset;           /* entity type alani (diferansiyel; 0 = bulmadi) */
    uint32_t hpOffset;             /* entity hp alani (0 = bulmadi) */
    uint32_t teamOffset;           /* entity team alani (0 = bulmadi) */
    uint32_t entCount;             /* son taramada kalan entity sayisi */
    uint32_t _pad;

    char     status[128];
    char     log[64][192];
};
#pragma pack(pop)
