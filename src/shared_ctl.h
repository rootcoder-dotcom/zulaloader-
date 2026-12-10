#pragma pack(push, 8)
#define ZCTL_MAGIC 0x5A43544Cu
#define ZCTL_VER   1u
#define ZCTL_NAME  L"Local\\zula_ctl"

enum : uint32_t {
    ZF_DRV_LOADED = 1u << 0,
    ZF_PID_VALID  = 1u << 1,
    ZF_OFFSETS_OK = 1u << 2,
    ZF_INJECTED   = 1u << 3,
    ZF_REQ_RESCAN = 1u << 8,
    ZF_REQ_EJECT  = 1u << 9,
    ZF_REQ_MENU   = 1u << 10,   /* menu ac/kapa istegi (halka uzerinden) */
};

struct Zctl {
    uint32_t magic, ver, flags;
    uint32_t pid, entityCount, resolvedFields, logHead;
    uint64_t acknexBase, viewAnchor;
    char     status[128];
    char     log[64][192];
};
#pragma pack(pop)
