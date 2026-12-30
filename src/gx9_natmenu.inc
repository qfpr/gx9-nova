/*
 * gx9_natmenu.inc — Native Panasonic LUMIX DC-GX9 Stock-Menu Fusion for NOVA
 *
 * Integrates NOVA directly into the GX9 stock main menu as an added root icon (✨)
 * at the bottom of the left root rail (y = 375..422, right below Playback ▶ and above [↩]),
 * and immediately expands NOVA's 2nd-level categories and 3rd-level settings in 1:1
 * native 864x480 Panasonic GX9 stock menu UI style (8 x 58px #010101/#111111 zebra rows,
 * #FFB316 amber highlight bar, black selected text, authentic left-rail cutout & [↩] back,
 * p/N page indicator + pill scrollbar, and in-place Panasonic choice/slider/confirm popups).
 */
#ifndef GX9_NATMENU_INC
#define GX9_NATMENU_INC

/* Verified GX9 V1.5 Stock Main Menu GUI state addresses (from hardware RAM diff):
 *   0x0612E740 (u8) : active stock root tab ID (0=Rec, 9=Video, 1=Custom, 2=Setup, 21=MyMenu, 3=Play)
 *   0x0612E74A (u8) : 0 = cursor on Left Root Rail, 1 = cursor inside Right List
 *   0x0612E74E (u16): 0x05EB when stock main menu is open, 0x0000 when closed
 *   0x0612E758 (u16): 0x0530 when stock main menu is open, 0x0000 when closed
 *   0x0612E760 (u8) : 27 = Left Root Rail focus, 31 = Right List focus (0 when closed)
 *   0x0612E764 (u8) : 1 = stock main menu active, 0 = closed
 */
#define GX9_STMENU_TAB_PA     0x0612E740u
#define GX9_STMENU_INLIST_PA  0x0612E74Au
#define GX9_STMENU_SIG1_PA    0x0612E74Eu
#define GX9_STMENU_SIG2_PA    0x0612E758u
#define GX9_STMENU_STATE_PA   0x0612E760u
#define GX9_STMENU_OPEN_PA    0x0612E764u

/* Exact GX9 Stock Menu 864x480 geometry & colours */
#define NM_W              864
#define NM_H              480
#define NM_RAIL_DIV_X     115   /* 6px vertical spine x = 115..120 */
#define NM_RAIL_DIV_W     6
#define NM_CUT_X          9
#define NM_CUT_Y0         374   /* NOVA root tab cutout y = 374..423 (50px tall, above [↩] @ y=425) */
#define NM_CUT_Y1         423
#define NM_NOVA_IC_CX     60
#define NM_NOVA_IC_CY     399

#define NM_ROW_X          127
#define NM_ROW_W          656   /* x = 127..782 */
#define NM_ROW_Y0         8     /* 8 rows * 58px = 464px -> y = 8..471 */
#define NM_ROW_H          58
#define NM_PAGE_ROWS      8

/* Exact GX9 Stock Menu RGB palette */
#define NM_C_BG           RGB(0, 0, 0)
#define NM_C_ZEBRA0       RGB(1, 1, 1)
#define NM_C_ZEBRA1       RGB(17, 17, 17)
#define NM_C_AMBER        RGB(255, 179, 22)  /* #FFB316 right-list selection bar */
#define NM_C_RAIL_YEL     RGB(255, 175, 22)  /* #FFAF16 left-rail focus cutout */
#define NM_C_NOVA_ACT     RGB(176, 68, 255)  /* Vibrant Lumix violet for active NOVA ✨ icon */
#define NM_C_NOVA_DIM     RGB(108, 24, 172)  /* Dimmed left-rail spine when focus is in right list */
#define NM_C_INK          RGB(0, 0, 0)
#define NM_C_TEXT         RGB(238, 238, 238)
#define NM_C_VAL          RGB(236, 236, 236)
#define NM_C_SUBVAL       RGB(205, 205, 205)
#define NM_C_DIM          RGB(68, 68, 68)
#define NM_C_PAGE         RGB(115, 115, 115)
#define NM_C_SB_BORDER    RGB(52, 52, 52)
#define NM_C_SB_THUMB     RGB(205, 205, 205)
#define NM_C_POP_BG0      RGB(12, 12, 12)
#define NM_C_POP_BG1      RGB(24, 24, 24)
/* Direct 0xRRGGBBAA native Panasonic AVIO Plane-6 OSD colours (0 g_to_osd pass!) */
#define NM_OSD(r, g, b)   (((u32)(r) << 24) | ((u32)(g) << 16) | ((u32)(b) << 8) | 0xffu)
#define NM_O_BG           NM_OSD(0, 0, 0)
#define NM_O_ZEBRA0       NM_OSD(1, 1, 1)
#define NM_O_ZEBRA1       NM_OSD(17, 17, 17)
#define NM_O_AMBER        NM_OSD(255, 179, 22)
#define NM_O_RAIL_YEL     NM_OSD(255, 175, 22)
#define NM_O_NOVA_ACT     NM_OSD(176, 68, 255)
#define NM_O_NOVA_DIM     NM_OSD(108, 24, 172)
#define NM_O_INK          NM_OSD(0, 0, 0)
#define NM_O_TEXT         NM_OSD(238, 238, 238)
#define NM_O_VAL          NM_OSD(236, 236, 236)
#define NM_O_SUBVAL       NM_OSD(205, 205, 205)
#define NM_O_DIM          NM_OSD(68, 68, 68)
#define NM_O_PAGE         NM_OSD(115, 115, 115)
#define NM_O_SB_BORDER    NM_OSD(52, 52, 52)
#define NM_O_SB_THUMB     NM_OSD(205, 205, 205)
#define NM_O_SB_TRACK     NM_OSD(44, 44, 44)
#define NM_O_POP_BG0      NM_OSD(12, 12, 12)
#define NM_O_POP_BG1      NM_OSD(24, 24, 24)
#define NM_O_POP_PANEL    NM_OSD(14, 14, 14)
#define NM_O_TOAST_BG     NM_OSD(18, 18, 18)
#define NM_O_POP_FRM      NM_OSD(104, 104, 104)

enum {
    NM_F_RAIL = 0,   /* Focus on Left Root Rail (✨ NOVA icon) */
    NM_F_CAT  = 1,   /* Focus on 2nd-level 8-category list */
    NM_F_LIST = 2    /* Focus inside 3rd-level (or deeper IT_SUB) setting list */
};

enum {
    NM_OV_NONE    = 0,
    NM_OV_CHOICE  = 1,  /* Panasonic vertical choice / ON-OFF / film-variant popup */
    NM_OV_INT     = 2,  /* Panasonic numeric step / bar adjuster */
    NM_OV_CONFIRM = 3,  /* Panasonic Yes / No danger confirmation */
    NM_OV_VERINFO = 4   /* Panasonic stock pure-black Version & Body Info screen */
};

/* Auto-extracted genuine GX9 stock menu inactive left rail (104x480, 4-bit gray RLE) */
static const uint8_t g_gx9_stock_rail_rle[1945] = {
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0x9du, 0x76u, 0x66u, 0xd7u, 0x76u, 0x76u, 0x03u, 0xd5u,
    0x03u, 0x76u, 0x76u, 0x06u, 0xd5u, 0x76u, 0x76u, 0x26u, 0xd3u, 0x76u, 0x76u, 0x46u, 0xd1u, 0x03u, 0x76u, 0x76u,
    0x46u, 0x03u, 0xc3u, 0x03u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x03u, 0xb4u, 0x76u, 0x76u, 0x76u, 0x76u,
    0x76u, 0x76u, 0x26u, 0x03u, 0xb3u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb3u, 0x76u, 0x76u, 0x76u,
    0x33u, 0x76u, 0x76u, 0x76u, 0xb3u, 0x76u, 0x76u, 0x46u, 0x03u, 0x87u, 0x03u, 0x76u, 0x76u, 0x46u, 0xb3u, 0x76u,
    0x76u, 0x26u, 0x03u, 0x8bu, 0x03u, 0x76u, 0x76u, 0x26u, 0xb3u, 0x76u, 0x76u, 0x16u, 0x8fu, 0x76u, 0x76u, 0x16u,
    0xb3u, 0x76u, 0x76u, 0x06u, 0x91u, 0x76u, 0x76u, 0x06u, 0xb3u, 0x76u, 0x76u, 0x93u, 0x76u, 0x76u, 0xb3u, 0x76u,
    0x66u, 0x03u, 0x93u, 0x03u, 0x76u, 0x66u, 0xb3u, 0x76u, 0x66u, 0x95u, 0x76u, 0x66u, 0xb3u, 0x76u, 0x66u, 0x95u,
    0x76u, 0x66u, 0xb3u, 0x76u, 0x66u, 0x95u, 0x76u, 0x66u, 0xb3u, 0x76u, 0x66u, 0x95u, 0x76u, 0x66u, 0xb3u, 0x76u,
    0x66u, 0x95u, 0x76u, 0x66u, 0xb3u, 0x76u, 0x66u, 0x95u, 0x76u, 0x66u, 0xb3u, 0x76u, 0x66u, 0x94u, 0x03u, 0x76u,
    0x66u, 0xb3u, 0x76u, 0x76u, 0x93u, 0x76u, 0x76u, 0xb3u, 0x76u, 0x76u, 0x03u, 0x91u, 0x76u, 0x76u, 0x06u, 0xb3u,
    0x76u, 0x76u, 0x06u, 0x03u, 0x8fu, 0x03u, 0x76u, 0x76u, 0x06u, 0xb3u, 0x76u, 0x76u, 0x26u, 0x8du, 0x76u, 0x76u,
    0x26u, 0xb3u, 0x76u, 0x76u, 0x36u, 0x03u, 0x89u, 0x03u, 0x76u, 0x76u, 0x36u, 0xb3u, 0x76u, 0x76u, 0x66u, 0x53u,
    0x76u, 0x76u, 0x66u, 0xb3u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb3u, 0x76u, 0x76u, 0x76u, 0x76u,
    0x76u, 0x76u, 0x36u, 0xb3u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb4u, 0x76u, 0x76u, 0x76u, 0x76u,
    0x76u, 0x76u, 0x16u, 0xb6u, 0x73u, 0x73u, 0x73u, 0x73u, 0x73u, 0x73u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0x82u, 0x13u,
    0x56u, 0x03u, 0x8cu, 0x13u, 0x56u, 0x03u, 0xc7u, 0x76u, 0x26u, 0x03u, 0x89u, 0x76u, 0x26u, 0x03u, 0xc4u, 0x76u,
    0x56u, 0x86u, 0x03u, 0x76u, 0x56u, 0xc2u, 0x76u, 0x76u, 0x85u, 0x76u, 0x76u, 0xc0u, 0x76u, 0x76u, 0x06u, 0x03u,
    0x83u, 0x76u, 0x76u, 0x06u, 0x03u, 0xbfu, 0x76u, 0x76u, 0x16u, 0x83u, 0x76u, 0x76u, 0x16u, 0xbeu, 0x76u, 0x76u,
    0x26u, 0x82u, 0x76u, 0x76u, 0x26u, 0xbeu, 0x76u, 0x76u, 0x26u, 0x03u, 0x81u, 0x76u, 0x76u, 0x26u, 0xbeu, 0x76u,
    0x76u, 0x26u, 0x82u, 0x76u, 0x76u, 0x26u, 0xbeu, 0x03u, 0x76u, 0x76u, 0x16u, 0x82u, 0x03u, 0x76u, 0x76u, 0x16u,
    0xbfu, 0x76u, 0x76u, 0x16u, 0x83u, 0x76u, 0x76u, 0x16u, 0xbfu, 0x03u, 0x76u, 0x76u, 0x03u, 0x83u, 0x03u, 0x76u,
    0x76u, 0xc1u, 0x76u, 0x66u, 0x03u, 0x85u, 0x76u, 0x66u, 0x03u, 0xc2u, 0x03u, 0x76u, 0x36u, 0x03u, 0x87u, 0x03u,
    0x76u, 0x36u, 0x03u, 0xc4u, 0x03u, 0x76u, 0x16u, 0x03u, 0x89u, 0x03u, 0x76u, 0x16u, 0xc9u, 0x13u, 0x06u, 0x23u,
    0x8eu, 0x23u, 0x06u, 0x23u, 0xffu, 0xffu, 0x98u, 0x76u, 0x76u, 0x76u, 0x76u, 0x06u, 0x03u, 0xb9u, 0x26u, 0x03u,
    0x86u, 0x76u, 0x76u, 0x76u, 0x76u, 0x26u, 0xb9u, 0x46u, 0x03u, 0x84u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb8u,
    0x66u, 0x03u, 0x82u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb8u, 0x76u, 0x06u, 0x03u, 0x80u, 0x76u, 0x76u, 0x76u,
    0x76u, 0x36u, 0xb8u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x66u, 0xb8u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x66u,
    0xb8u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x66u, 0xb8u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x66u, 0xb8u, 0x76u,
    0x76u, 0x76u, 0x76u, 0x76u, 0x66u, 0xb8u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x66u, 0xb8u, 0x76u, 0x76u, 0x76u,
    0x76u, 0x76u, 0x66u, 0xb8u, 0x76u, 0x06u, 0x03u, 0x80u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb8u, 0x66u, 0x03u,
    0x82u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb8u, 0x56u, 0x03u, 0x83u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xb8u,
    0x36u, 0x03u, 0x85u, 0x76u, 0x76u, 0x76u, 0x76u, 0x26u, 0xb9u, 0x13u, 0x06u, 0x88u, 0x76u, 0x76u, 0x76u, 0x76u,
    0x06u, 0x03u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xfeu, 0x63u, 0xbeu, 0x13u, 0x66u, 0x13u, 0x93u, 0x03u, 0x76u, 0x16u, 0x03u, 0xbau, 0x03u, 0x76u,
    0x46u, 0x03u, 0x8fu, 0x03u, 0x76u, 0x56u, 0x03u, 0xb7u, 0x76u, 0x76u, 0x06u, 0x03u, 0x8cu, 0x76u, 0x76u, 0x16u,
    0x03u, 0xb4u, 0x66u, 0x53u, 0x56u, 0x03u, 0x8au, 0x76u, 0x76u, 0x36u, 0x03u, 0xb2u, 0x56u, 0x88u, 0x03u, 0x26u,
    0x03u, 0x8au, 0x76u, 0x76u, 0x56u, 0xb1u, 0x03u, 0x36u, 0x03u, 0x8bu, 0x06u, 0x03u, 0x8au, 0x03u, 0x76u, 0x76u,
    0x66u, 0xb0u, 0x46u, 0x99u, 0x76u, 0x26u, 0x03u, 0xbcu, 0x36u, 0x99u, 0x03u, 0x76u, 0x16u, 0x03u, 0xbcu, 0x46u,
    0x99u, 0x76u, 0x26u, 0xbdu, 0x46u, 0x99u, 0x76u, 0x16u, 0xbeu, 0x46u, 0x99u, 0x76u, 0x16u, 0xbeu, 0x03u, 0x36u,
    0x99u, 0x76u, 0x26u, 0xbeu, 0x36u, 0x99u, 0x03u, 0x76u, 0x16u, 0x03u, 0xbdu, 0x46u, 0x8cu, 0x03u, 0x8bu, 0x76u,
    0x26u, 0xbdu, 0x03u, 0x46u, 0x8au, 0x03u, 0x06u, 0x03u, 0x89u, 0x76u, 0x76u, 0x76u, 0x06u, 0xb1u, 0x56u, 0x03u,
    0x86u, 0x03u, 0x36u, 0x03u, 0x86u, 0x03u, 0x76u, 0x76u, 0x76u, 0x06u, 0xb3u, 0x76u, 0x33u, 0x66u, 0x03u, 0x84u,
    0x03u, 0x76u, 0x76u, 0x76u, 0x06u, 0x03u, 0xb4u, 0x03u, 0x76u, 0x76u, 0x85u, 0x03u, 0x76u, 0x76u, 0x76u, 0x06u,
    0x03u, 0xb6u, 0x03u, 0x76u, 0x46u, 0x03u, 0x85u, 0x76u, 0x76u, 0x76u, 0x16u, 0x03u, 0xbau, 0x13u, 0x46u, 0x13u,
    0x87u, 0x76u, 0x76u, 0x76u, 0x06u, 0x03u, 0xcbu, 0x03u, 0x76u, 0x56u, 0x81u, 0x13u, 0x36u, 0x23u, 0xccu, 0x03u,
    0x76u, 0x46u, 0x03u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x76u, 0x56u, 0x03u, 0xd7u, 0x76u, 0x56u, 0xd7u,
    0x03u, 0x76u, 0x56u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x76u, 0x56u,
    0x03u, 0xd7u, 0x76u, 0x56u, 0xd7u, 0x03u, 0x76u, 0x56u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x03u, 0x76u,
    0x46u, 0x03u, 0xd7u, 0x76u, 0x56u, 0x03u, 0xd7u, 0x76u, 0x56u, 0xd8u, 0x03u, 0x76u, 0x46u, 0xd9u, 0x76u, 0x36u,
    0x03u, 0xdbu, 0x76u, 0x16u, 0x03u, 0xdcu, 0x03u, 0x76u, 0x03u, 0xdfu, 0x56u, 0xe2u, 0x03u, 0x16u, 0x03u, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xfeu, 0x23u, 0x26u, 0x13u,
    0xddu, 0x03u, 0x76u, 0x26u, 0x03u, 0xd8u, 0x03u, 0x76u, 0x66u, 0x03u, 0xd5u, 0x76u, 0x76u, 0x16u, 0x03u, 0xd3u,
    0x76u, 0x76u, 0x36u, 0x03u, 0xd1u, 0x76u, 0x76u, 0x56u, 0x03u, 0xcfu, 0x03u, 0x76u, 0x76u, 0x66u, 0xcfu, 0x76u,
    0x26u, 0x03u, 0xdbu, 0x76u, 0x26u, 0xdcu, 0x76u, 0x16u, 0xdcu, 0x76u, 0x16u, 0x03u, 0xdcu, 0x76u, 0x16u, 0x03u,
    0xdcu, 0x03u, 0x76u, 0x16u, 0xddu, 0x76u, 0x26u, 0xdcu, 0x76u, 0x26u, 0x03u, 0xdau, 0x76u, 0x76u, 0x76u, 0x06u,
    0xccu, 0x03u, 0x76u, 0x76u, 0x76u, 0x06u, 0x03u, 0xcbu, 0x03u, 0x76u, 0x76u, 0x76u, 0x06u, 0x03u, 0xcbu, 0x03u,
    0x76u, 0x76u, 0x76u, 0x06u, 0x03u, 0xcbu, 0x76u, 0x76u, 0x76u, 0x16u, 0x03u, 0xcbu, 0x76u, 0x76u, 0x76u, 0x06u,
    0x03u, 0xcbu, 0x03u, 0x76u, 0x56u, 0x81u, 0x73u, 0xcdu, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x03u, 0x76u, 0x46u,
    0x03u, 0xd7u, 0x76u, 0x56u, 0x03u, 0xd7u, 0x76u, 0x56u, 0xd7u, 0x03u, 0x76u, 0x56u, 0xd7u, 0x03u, 0x76u, 0x46u,
    0x03u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x76u, 0x56u, 0x03u, 0xd7u, 0x76u, 0x56u, 0xd7u, 0x03u, 0x76u,
    0x56u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xd7u, 0x76u, 0x56u, 0x03u, 0xd7u,
    0x76u, 0x56u, 0xd9u, 0x76u, 0x46u, 0xdau, 0x76u, 0x26u, 0x03u, 0xdbu, 0x76u, 0x16u, 0x03u, 0xddu, 0x76u, 0x03u,
    0xdfu, 0x03u, 0x46u, 0xe2u, 0x33u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xe1u, 0x03u, 0xe1u, 0x03u, 0x76u, 0x13u, 0xdau, 0x03u, 0x76u, 0x46u, 0x03u, 0xd6u, 0x03u,
    0x76u, 0x76u, 0x03u, 0xd4u, 0x03u, 0x76u, 0x76u, 0x26u, 0xd2u, 0x03u, 0x76u, 0x76u, 0x46u, 0xd1u, 0x76u, 0x76u,
    0x56u, 0x03u, 0xcfu, 0x76u, 0x76u, 0x76u, 0xcfu, 0x76u, 0x76u, 0x76u, 0x03u, 0xcdu, 0x76u, 0x76u, 0x76u, 0x16u,
    0xcdu, 0x76u, 0x76u, 0x76u, 0x16u, 0xcdu, 0x76u, 0x76u, 0x76u, 0x16u, 0xcdu, 0x76u, 0x76u, 0x76u, 0x16u, 0xcdu,
    0x76u, 0x76u, 0x76u, 0x16u, 0xceu, 0x76u, 0x76u, 0x76u, 0x03u, 0xceu, 0x76u, 0x76u, 0x76u, 0xd0u, 0x76u, 0x76u,
    0x56u, 0x03u, 0xd0u, 0x03u, 0x76u, 0x76u, 0x46u, 0xd2u, 0x03u, 0x76u, 0x76u, 0x26u, 0xd4u, 0x03u, 0x76u, 0x76u,
    0x03u, 0xd7u, 0x03u, 0x76u, 0x46u, 0x03u, 0xdau, 0x73u, 0x23u, 0xd8u, 0x13u, 0x56u, 0x13u, 0x56u, 0x13u, 0xd2u,
    0x03u, 0x76u, 0x76u, 0x46u, 0x03u, 0xceu, 0x03u, 0x76u, 0x76u, 0x76u, 0x16u, 0x03u, 0xc9u, 0x03u, 0x76u, 0x76u,
    0x76u, 0x46u, 0x03u, 0xc7u, 0x03u, 0x76u, 0x76u, 0x76u, 0x76u, 0x03u, 0xc4u, 0x76u, 0x76u, 0x76u, 0x76u, 0x26u,
    0x03u, 0xc2u, 0x76u, 0x76u, 0x76u, 0x76u, 0x46u, 0x03u, 0xc0u, 0x03u, 0x76u, 0x76u, 0x76u, 0x76u, 0x56u, 0xbfu,
    0x03u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0xbeu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x16u, 0xbcu, 0x03u, 0x76u,
    0x76u, 0x76u, 0x76u, 0x76u, 0x16u, 0xbcu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x26u, 0x03u, 0xbbu, 0x76u, 0x76u,
    0x76u, 0x76u, 0x76u, 0x36u, 0xbau, 0x03u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x36u, 0xbau, 0x76u, 0x76u, 0x76u,
    0x76u, 0x76u, 0x46u, 0xbau, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x46u, 0xbau, 0x73u, 0x73u, 0x73u, 0x73u, 0x73u,
    0x43u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xbdu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0xafu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u,
    0x76u, 0x76u, 0xafu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0xafu, 0x36u, 0x73u, 0x73u, 0x73u, 0x73u,
    0x73u, 0x73u, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu,
    0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0x8eu, 0x06u, 0x03u, 0x9eu, 0x36u, 0xafu, 0x36u,
    0x8eu, 0x26u, 0x13u, 0x9bu, 0x36u, 0xafu, 0x36u, 0x8eu, 0x56u, 0x13u, 0x98u, 0x36u, 0xafu, 0x36u, 0x8eu, 0x76u,
    0x06u, 0x03u, 0x96u, 0x36u, 0xafu, 0x36u, 0x8eu, 0x76u, 0x36u, 0x03u, 0x93u, 0x36u, 0xafu, 0x36u, 0x8eu, 0x76u,
    0x66u, 0x03u, 0x90u, 0x36u, 0xafu, 0x36u, 0x8eu, 0x76u, 0x76u, 0x06u, 0x13u, 0x8du, 0x36u, 0xafu, 0x36u, 0x8eu,
    0x76u, 0x76u, 0x36u, 0x13u, 0x8au, 0x36u, 0xafu, 0x36u, 0x8eu, 0x76u, 0x76u, 0x36u, 0x03u, 0x8bu, 0x36u, 0xafu,
    0x36u, 0x8eu, 0x76u, 0x76u, 0x06u, 0x13u, 0x8du, 0x36u, 0xafu, 0x36u, 0x8eu, 0x76u, 0x56u, 0x13u, 0x90u, 0x36u,
    0xafu, 0x36u, 0x8eu, 0x76u, 0x36u, 0x03u, 0x93u, 0x36u, 0xafu, 0x36u, 0x8eu, 0x76u, 0x06u, 0x03u, 0x96u, 0x36u,
    0xafu, 0x36u, 0x8eu, 0x56u, 0x13u, 0x98u, 0x36u, 0xafu, 0x36u, 0x8eu, 0x26u, 0x13u, 0x9bu, 0x36u, 0xafu, 0x36u,
    0x8eu, 0x06u, 0x03u, 0x9eu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu,
    0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0xafu, 0x36u, 0x73u, 0x73u, 0x73u, 0x73u, 0x73u,
    0x73u, 0x36u, 0xafu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0xafu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u,
    0x76u, 0x76u, 0xafu, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0xffu, 0xffu, 0xffu, 0xd5u, 0x71u, 0x71u, 0x71u, 0x71u, 0x71u, 0x71u, 0x71u, 0x71u, 0x21u, 0xa3u, 0x11u, 0x02u,
    0x11u, 0xbbu, 0x01u, 0x02u, 0x11u, 0xa1u, 0x21u, 0xc0u, 0x31u, 0x9du, 0x31u, 0xc2u, 0x31u, 0x9cu, 0x11u, 0x02u,
    0xc4u, 0x12u, 0x01u, 0x9bu, 0x31u, 0xc4u, 0x21u, 0x9bu, 0x31u, 0xc4u, 0x21u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu,
    0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu,
    0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0x96u, 0x06u, 0x0du, 0xaeu, 0x01u, 0x9bu, 0x21u, 0x94u, 0x06u, 0x2du, 0xaeu,
    0x01u, 0x9bu, 0x21u, 0x92u, 0x06u, 0x4du, 0xaeu, 0x01u, 0x9bu, 0x21u, 0x8fu, 0x06u, 0x7du, 0xaeu, 0x01u, 0x9bu,
    0x21u, 0x8du, 0x06u, 0x7du, 0x1du, 0xaeu, 0x01u, 0x9bu, 0x21u, 0x8au, 0x16u, 0x7du, 0x7du, 0x7du, 0x7du, 0x3du,
    0x16u, 0x94u, 0x01u, 0x9bu, 0x21u, 0x89u, 0x7du, 0x7du, 0x7du, 0x7du, 0x7du, 0x1du, 0x16u, 0x91u, 0x01u, 0x9bu,
    0x21u, 0x8bu, 0x06u, 0x7du, 0x7du, 0x7du, 0x7du, 0x7du, 0x0du, 0x06u, 0x90u, 0x01u, 0x9bu, 0x21u, 0x8du, 0x06u,
    0x7du, 0x1du, 0x96u, 0x16u, 0x5du, 0x8fu, 0x01u, 0x9bu, 0x21u, 0x8fu, 0x06u, 0x7du, 0x99u, 0x06u, 0x4du, 0x8eu,
    0x01u, 0x9bu, 0x21u, 0x92u, 0x06u, 0x4du, 0x9bu, 0x4du, 0x8du, 0x01u, 0x9bu, 0x21u, 0x94u, 0x06u, 0x2du, 0x9cu,
    0x4du, 0x8cu, 0x01u, 0x9bu, 0x21u, 0x96u, 0x16u, 0x9du, 0x3du, 0x8cu, 0x01u, 0x9bu, 0x21u, 0xb6u, 0x06u, 0x3du,
    0x8bu, 0x01u, 0x9bu, 0x21u, 0xb7u, 0x3du, 0x8bu, 0x01u, 0x9bu, 0x21u, 0xb7u, 0x3du, 0x8bu, 0x01u, 0x9bu, 0x21u,
    0xb7u, 0x3du, 0x8bu, 0x01u, 0x9bu, 0x21u, 0xb7u, 0x3du, 0x8bu, 0x01u, 0x9bu, 0x21u, 0xb7u, 0x3du, 0x8bu, 0x01u,
    0x9bu, 0x21u, 0xb7u, 0x3du, 0x8bu, 0x01u, 0x9bu, 0x21u, 0xb6u, 0x06u, 0x2du, 0x06u, 0x8bu, 0x01u, 0x9bu, 0x21u,
    0xb6u, 0x3du, 0x8cu, 0x01u, 0x9bu, 0x21u, 0xb5u, 0x3du, 0x06u, 0x8cu, 0x01u, 0x9bu, 0x21u, 0xb4u, 0x4du, 0x8du,
    0x01u, 0x9bu, 0x21u, 0xb2u, 0x06u, 0x4du, 0x8eu, 0x01u, 0x9bu, 0x21u, 0xadu, 0x26u, 0x6du, 0x8fu, 0x01u, 0x9bu,
    0x21u, 0x8du, 0x7du, 0x7du, 0x7du, 0x7du, 0x7du, 0x06u, 0x90u, 0x01u, 0x9bu, 0x21u, 0x8du, 0x7du, 0x7du, 0x7du,
    0x7du, 0x5du, 0x06u, 0x92u, 0x01u, 0x9bu, 0x21u, 0x8du, 0x7du, 0x7du, 0x7du, 0x7du, 0x2du, 0x16u, 0x94u, 0x01u,
    0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u,
    0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u,
    0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u,
    0x9bu, 0x21u, 0xc7u, 0x01u, 0x9bu, 0x21u, 0xc7u, 0x01u, 0x91u,
};

/* 6 High-cohesion second-level categories immediately expanded when NOVA root icon is selected */
#define NM_NCATS 6

typedef struct {
    const char *title_zh;
    uint8_t     s9_icon;    /* glyph index in F_S9IS */
    uint8_t     kind;       /* 0..5 */
    uint8_t     scale_pct;  /* calibrated to match GX9 stock 43..53 x 34..38 category icons */
} nm_cat_def_t;

static const nm_cat_def_t g_nm_cats[NM_NCATS] = {
    { "色彩与胶片",     S9S_N_FILM,      0, 100 }, /* 41x38 (matches stock 36..38px row icon height) */
    { "影调与颗粒",     S9S_IQ,          1, 112 }, /* 41x36 */
    { "视频与码率",     S9S_N_VIDEO,     2, 117 }, /* 44x37 */
    { "曝光与快门",     S9S_N_EXPO,      3, 102 }, /* 43x36 (exact 1:1 match to stock [+/-] 43x36!) */
    { "取景辅助与显示", S9S_N_OVERLAY,   4, 112 }, /* 48x36 (matches stock [FOCUS]/[i] 48..53x34) */
    { "操作与系统",     S9S_N_TOOLS,     5,  98 }, /* 42x38 (matches stock lens/wrench 45x38) */
};

#define NM_MAX_ITEMS 64
#define NM_MAX_DEPTH 6

typedef struct {
    const page *pg;        /* NULL for synthetic Cat 0 / Cat 1 */
    uint8_t     cat_kind;  /* 0..7 */
    int16_t     sel;
} nm_level_t;

static volatile uint8_t g_nm_open       = 0;
static volatile uint8_t g_nm_delegated  = 0;
static uint8_t          g_nm_over_stock = 0;
static uint8_t          g_nm_peek       = 0;
static uint8_t          g_nm_focus      = NM_F_CAT;
static int              g_nm_cat_sel    = 0;

static nm_level_t       g_nm_stk[NM_MAX_DEPTH];
static int              g_nm_depth      = 0;
static item            *g_nm_items[NM_MAX_ITEMS];
static int              g_nm_nitems     = 0;

/* Popup / overlay state */
static uint8_t          g_nm_ov         = NM_OV_NONE;
static item            *g_nm_ov_it      = 0;
static int              g_nm_ov_sel     = 0;
static int              g_nm_ov_scroll  = 0;
static int              g_nm_ov_n       = 0;
static int              g_nm_ov_orig    = 0;
static uint8_t          g_nm_ov_is_tog  = 0;
static uint8_t          g_nm_ov_is_fvar = 0;

/* Toast notification inside native menu */
static char             g_nm_toast[96];
static uint32_t         g_nm_toast_until = 0;

/* Input repeat / save / handoff helpers */
static int8_t           g_nm_rep_dir    = 0;
static uint16_t         g_nm_rep_cnt    = 0;
static uint32_t         g_nm_swallow    = 0;
static uint8_t          g_nm_pulse_ticks = 0;
static uint32_t         g_nm_pulse_key  = 0;
static uint8_t          g_nm_rail_pre_ticks = 0;
static uint8_t          g_nm_rail_pre_tries = 0;
static volatile uint8_t g_nm_handoff_active = 0;
static uint8_t          g_nm_handoff_target = 0;
static uint8_t          g_nm_handoff_phase  = 0;
static uint8_t          g_nm_handoff_budget = 0;
static uint32_t         g_nm_handoff_key    = 0;
static uint8_t          g_nm_pos_dirty  = 0;
static uint8_t          g_nm_cfg_dirty  = 0;
static uint8_t          g_nm_save_gap   = 0;
static volatile uint8_t g_nm_touch_open_req = 0;
static volatile uint8_t g_nm_auto_open_req  = 0;
static volatile uint8_t g_nm_closing_ticks  = 0;
static volatile uint8_t g_nm_cur_ready      = 0;
static uint8_t          g_nm_fb_rail_tag[2] = { 0, 0 };
static uint32_t         g_nm_gcache_gen     = 1;
static uint8_t          g_nm_gcache_dirty   = 1;
static uint8_t          g_nm_drag_slider = 0;
static uint8_t          g_nm_tp_arm      = 0;
static uint8_t          g_nm_tp_drag     = 0;
static int16_t          g_nm_tp_x0       = 0;
static int16_t          g_nm_tp_y0       = 0;
static int16_t          g_nm_tp_base     = 0;

/* Static .bss glyph & icon decode scratch buffers (0 bytes on ThreadX Task 0x08 / AVIO stacks!) */
static uint8_t          g_nm_glyph_buf[72 * 56];
static uint8_t          g_nm_icon_buf[64 * 48];
static int16_t          g_nm_ascii_idx[128];

typedef struct {
    uint8_t w, h;
    uint8_t cov[64 * 48];
} nm_baked_ic_t;

static nm_baked_ic_t    g_nm_rail_nova_ic;
static nm_baked_ic_t    g_nm_cat_baked[NM_NCATS];

/* Persistent NOVA native-menu state (A:\GX9NM.CFG):
 * Remembers last active root tab (NOVA vs stock), category, sub-page depth/row, and Sim ND */
#define GX9_NMCFG_MAGIC 0x314D4E47u /* "GNM1" */
typedef struct {
    uint32_t magic;
    uint8_t  last_on_nova;
    uint8_t  cat_sel;
    uint8_t  depth;        /* 0 = 2nd-level categories, 1 = 3rd-level setting list */
    uint8_t  waveform_enc; /* 0 = legacy default (OFF), 1 = OFF, 2 = ON */
    int16_t  item_sel;
    int8_t   nd_choice;
    int8_t   nd_align;
    uint32_t reserved;     /* bits0..1=boot_wf_enc, bit3=wf_pos_valid_v2, bits8..18=wf_x, bits20..29=wf_y */
} gx9_nm_state_t;

static uint8_t          g_nm_boot_wf_enc  = 0;
#ifdef GX9_FLASH_ENH
static uint8_t          g_nm_boot_flash_valid = 0u;
static uint8_t          g_nm_boot_single_pf   = 1u;
static uint8_t          g_nm_boot_fel_mode    = 1u;
extern int              gx9_single_preflash;
extern int              gx9_fel_mode;
extern void             gx9_flash_fel_on_mode_changed(void);
extern void             gx9_flash_fel_unlock(int notify_ext);
#endif

static uint8_t          g_nm_last_on_nova = 0;
static uint8_t          g_nm_saved_depth  = 0;
static int16_t          g_nm_saved_sel    = 0;
static uint8_t          g_nm_stock_vis_prev = 0;

/* Cached 51x38 (visible 46x37, matching stock rail icons 45..56 x 34..42) alpha mask of S9T_NOVA (✨) */
#define NM_STAMP_W        51
#define NM_STAMP_H        38
static uint8_t          g_nm_stamp_cov[NM_STAMP_W * NM_STAMP_H];
static uint8_t          g_nm_stamp_ready = 0;
static uint32_t         g_nm_stamped_pa  = 0;

/* Snapshot of genuine stock Plane-6 PA & native Panasonic 60Hz VBlank Plane-6 commit + latch
 * (matches official AVIO_PLANE_SetOsdDisplaySource @ 0x0405F850:
 *  0x0405F1BA updates staging bank + 0x05F8D890 -> 0x0408D25C/0x0408D268 arms VBlank Plane-6 latch ->
 *  0x0406122E(2) wakes AVIO VBlank task, with ZERO g_nm_in_self_flip SMP hook bypass!) */
typedef int  (*gx9_avio_update_plane_fn)(uint32_t disp_ch, uint32_t plane_id,
                                         uint32_t fb_pa, uint32_t field_off);
typedef void (*gx9_avio_latch_plane_fn)(uint32_t disp_ch);
typedef void (*gx9_avio_kick_vblank_fn)(uint32_t mode);
#define GX9_AVIO_UPDATE_PLANE    ((gx9_avio_update_plane_fn)0x0405F1BBu)
#define GX9_AVIO_LATCH_OSD       ((gx9_avio_latch_plane_fn)0x0408D25Du)
#define GX9_AVIO_LATCH_OSD_ZOOM  ((gx9_avio_latch_plane_fn)0x0408D269u)
#define GX9_AVIO_KICK_VBLANK     ((gx9_avio_kick_vblank_fn)0x0406122Fu)

static uint32_t          g_nm_plane6_desc[20];
static uint8_t           g_nm_have_plane6       = 0;
static volatile uint32_t g_nm_last_stock_osd_pa = 0;

static uint32_t gx9_natmenu_stock_osd_pa(void)
{
    uint32_t pa = g_nm_last_stock_osd_pa;
    if (pa >= 0x10000000u && pa < 0x1E000000u && (pa & 3u) == 0u &&
        pa != NOVA_FB0_PA && pa != NOVA_FB1_PA) {
        return pa;
    }
    pa = GX9_OSD_FRONT_PTR;
    if (pa >= 0x10000000u && pa < 0x1E000000u && (pa & 3u) == 0u &&
        pa != NOVA_FB0_PA && pa != NOVA_FB1_PA) {
        return pa;
    }
    return g_saved_osd_ptr;
}

static void gx9_natmenu_note_stock_pa(uint32_t pa)
{
    if (pa >= 0x10000000u && pa < 0x1E000000u && (pa & 3u) == 0u &&
        pa != NOVA_FB0_PA && pa != NOVA_FB1_PA && pa != NOVA_HUD_PA) {
        g_nm_last_stock_osd_pa = pa;
    }
}

static void gx9_natmenu_save_plane6_desc(const uint32_t *desc)
{
    if (!desc || desc[2] != 6u) return;
    /* Only snapshot genuine stock Plane-6 descriptors (never overwrite with NOVA FB addresses) */
    if (desc[3] == NOVA_FB0_PA || desc[3] == NOVA_FB1_PA) return;
    gx9_natmenu_note_stock_pa(desc[3]);
    for (int i = 0; i < 20; i++) {
        g_nm_plane6_desc[i] = desc[i];
    }
    g_nm_have_plane6 = 1u;
}

/* Immediate 60Hz next-VBlank Plane-6 flip on real GX9 hardware:
 * Matches Panasonic's AVIO_PLANE_SetOsdDisplaySource (0x0405F850):
 *   1. 0x0405F1BA writes fb_pa into staging shadow bank & master descriptor table (0x05F8D890/9A0)
 *   2. 0x0408D25C / 0x0408D268 sets *(0x05EC40F0/F4/FC) = 1 so VBlank ISR 0x0408D39C latches Plane 6
 *   3. 0x0406122E(2) wakes AVIO VBlank task to sync both ping-pong shadow banks cleanly */
static void gx9_natmenu_commit_plane6_hw(uint32_t fb_pa)
{
    if (fb_pa < 0x10000000u || fb_pa >= 0x1E000000u || (fb_pa & 3u) != 0u) return;

    __asm__ volatile ("dsb sy" ::: "memory");
    int kicked = 0;
    if (*(volatile uint32_t *)0x05F8D898u == 6u) {
        GX9_AVIO_UPDATE_PLANE(0u, 6u, fb_pa, 0u);
        GX9_AVIO_LATCH_OSD(0u);
        kicked = 1;
    }
    if (*(volatile uint32_t *)0x05F8D9A8u == 6u) {
        GX9_AVIO_UPDATE_PLANE(1u, 6u, fb_pa, 0u);
        if (*(volatile uint32_t *)0x05EC4150u != 0u) {
            GX9_AVIO_LATCH_OSD_ZOOM(1u);
        } else {
            GX9_AVIO_LATCH_OSD(1u);
        }
        kicked = 1;
    }
    if (kicked) {
        __asm__ volatile ("dsb sy" ::: "memory");
        GX9_AVIO_KICK_VBLANK(2u);
    }
}

/* Route SD I/O and shooting-screen checks through gx9_usb_route_r3.c's USB Mass Storage guards */
#ifdef p_plain_shooting
#undef p_plain_shooting
#define GX9_NM_RESTORE_PLAIN 1
#endif
#ifdef p_file_write
#undef p_file_write
#define GX9_NM_RESTORE_FWRITE 1
#endif
#ifdef p_file_remove
#undef p_file_remove
#define GX9_NM_RESTORE_FREMOVE 1
#endif
extern int p_plain_shooting(void);
extern int p_file_write(const char *path, const void *src, u32 len);
extern int p_file_remove(const char *path);

#include "gx9_natmenu_font.inc"

extern int ui_lut_strength;
extern int menu_touch_on;
extern int gx9_nd_choice;
extern int gx9_nd_align_mode;
extern int gx9_waveform_on;
extern void gx9_waveform_withdraw(void);
extern void gx9_nd_select(void);
extern void gx9_sync_ui_modes_from_hw(void);
extern const char *gx9_batt_text(int with_volt, int two_dec);
extern int gx9_feat_save_now(void);
extern const unsigned char asset_blob_s9[];
extern char *s_cat(char *d, const char *s);
extern int fmt_int(char *d, int v);
extern void pages_luts_changed(void);
extern const page *const *menu_pages(int *n);
extern void menu_delegate(int what, const page *pg, void (*ret)(int));

static inline int nm_clamp(int v, int lo, int hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static void nm_snapshot_cursor(void)
{
    if (g_nm_depth >= 1) {
        g_nm_saved_depth = 1u;
        g_nm_saved_sel = g_nm_stk[0].sel;
    } else {
        g_nm_saved_depth = 0u;
        g_nm_saved_sel = 0;
    }
}

static void nm_state_save(void)
{
    gx9_nm_state_t s;
    memset(&s, 0, sizeof(s));
    s.magic        = GX9_NMCFG_MAGIC;
    s.last_on_nova = g_nm_last_on_nova ? 1u : 0u;
    s.cat_sel      = (uint8_t)nm_clamp(g_nm_cat_sel, 0, NM_NCATS - 1);
    s.depth        = g_nm_saved_depth ? 1u : 0u;
    s.waveform_enc = gx9_waveform_on ? 2u : 1u;
    s.item_sel     = g_nm_saved_sel;
    s.nd_choice    = (int8_t)nm_clamp(gx9_nd_choice, 0, 4);
    s.nd_align     = (int8_t)nm_clamp(gx9_nd_align_mode, 0, 2);
    s.reserved     = ((uint32_t)g_nm_boot_wf_enc & 3u) |
                     8u |
#ifdef GX9_FLASH_ENH
                     4u |
                     ((gx9_single_preflash ? 1u : 0u) << 4) |
                     (((uint32_t)nm_clamp(gx9_fel_mode, 0, 2) & 3u) << 5) |
                     ((g_nm_boot_flash_valid ? 1u : 0u) << 7) |
                     ((g_nm_boot_single_pf ? 1u : 0u) << 19) |
                     (((uint32_t)(g_nm_boot_fel_mode & 3u)) << 30) |
#endif
                     (((uint32_t)(gx9_wf_x & 0x7FF)) << 8) |
                     (((uint32_t)(gx9_wf_y & 0x3FF)) << 20);
    p_file_write("A:\\GX9NM.CFG", &s, sizeof(s));
}

static void nm_state_load(void)
{
    gx9_nm_state_t s;
    memset(&s, 0, sizeof(s));
    int n = p_file_read("A:\\GX9NM.CFG", &s, sizeof(s));
    if (n == (int)sizeof(s) && s.magic == GX9_NMCFG_MAGIC) {
        g_nm_last_on_nova = s.last_on_nova ? 1u : 0u;
        g_nm_cat_sel      = nm_clamp((int)s.cat_sel, 0, NM_NCATS - 1);
        g_nm_saved_depth  = (s.depth == 1u) ? 1u : 0u;
        g_nm_saved_sel    = (s.item_sel >= 0) ? s.item_sel : 0;
        g_nm_boot_wf_enc  = (uint8_t)(s.reserved & 3u);
#ifdef GX9_FLASH_ENH
        g_nm_boot_flash_valid = (s.reserved & 0x80u) ? 1u : 0u;
        g_nm_boot_single_pf   = (s.reserved & (1u << 19)) ? 1u : 0u;
        g_nm_boot_fel_mode    = (uint8_t)((s.reserved >> 30) & 3u);
        if (g_nm_boot_fel_mode > 2u) g_nm_boot_fel_mode = 1u;
#endif
        if (s.reserved & 8u) {
            int sx = (int)((s.reserved >> 8) & 0x7FFu);
            int sy = (int)((s.reserved >> 20) & 0x3FFu);
            gx9_waveform_set_pos(sx, sy);
        }
        if (gx9_boot_mode == 0) {
            if (s.waveform_enc == 1u || s.waveform_enc == 2u) {
                gx9_waveform_on = (s.waveform_enc == 2u) ? 1 : 0;
            }
#ifdef GX9_FLASH_ENH
            if (s.reserved & 4u) {
                gx9_single_preflash = (s.reserved & 0x10u) ? 1 : 0;
                gx9_fel_mode        = nm_clamp((int)((s.reserved >> 5) & 3u), 0, 2);
            }
#endif
            gx9_nd_align_mode = nm_clamp((int)s.nd_align, 0, 2);
            int want_nd = nm_clamp((int)s.nd_choice, 0, 4);
            if (want_nd != gx9_nd_choice) {
                gx9_nd_choice = want_nd;
                gx9_nd_select();
            }
        } else {
            if (g_nm_boot_wf_enc == 1u || g_nm_boot_wf_enc == 2u) {
                gx9_waveform_on = (g_nm_boot_wf_enc == 2u) ? 1 : 0;
            }
#ifdef GX9_FLASH_ENH
            if (g_nm_boot_flash_valid) {
                gx9_single_preflash = g_nm_boot_single_pf ? 1 : 0;
                gx9_fel_mode        = nm_clamp((int)g_nm_boot_fel_mode, 0, 2);
            }
#endif
        }
    }
#ifdef GX9_FLASH_ENH
    gx9_flash_fel_on_mode_changed();
#endif
}

static void nm_mark_pos_dirty(void)
{
    nm_snapshot_cursor();
    g_nm_pos_dirty = 1u;
}

static void nm_mark_dirty(void)
{
    nm_snapshot_cursor();
    g_nm_pos_dirty = 1u;
    g_nm_cfg_dirty = 1u;
}

void gx9_natmenu_note_waveform_changed(void)
{
    if (!gx9_waveform_on) {
        gx9_waveform_withdraw();
    }
    nm_mark_pos_dirty();
}

void gx9_natmenu_note_waveform_pos_changed(void)
{
    nm_mark_pos_dirty();
}

#ifdef GX9_FLASH_ENH
void gx9_natmenu_note_flash_cfg_changed(void)
{
    gx9_flash_fel_on_mode_changed();
    nm_mark_pos_dirty();
}
#endif

void gx9_natmenu_on_boot_save_default(void)
{
    g_nm_boot_wf_enc = gx9_waveform_on ? 2u : 1u;
#ifdef GX9_FLASH_ENH
    g_nm_boot_flash_valid = 1u;
    g_nm_boot_single_pf   = gx9_single_preflash ? 1u : 0u;
    g_nm_boot_fel_mode    = (uint8_t)nm_clamp(gx9_fel_mode, 0, 2);
#endif
    nm_mark_pos_dirty();
}

void gx9_natmenu_on_boot_restore_default(void)
{
    if (g_nm_boot_wf_enc == 1u || g_nm_boot_wf_enc == 2u) {
        gx9_waveform_on = (g_nm_boot_wf_enc == 2u) ? 1 : 0;
        if (!gx9_waveform_on) gx9_waveform_withdraw();
    }
#ifdef GX9_FLASH_ENH
    if (g_nm_boot_flash_valid) {
        gx9_single_preflash = g_nm_boot_single_pf ? 1 : 0;
        gx9_fel_mode        = nm_clamp((int)g_nm_boot_fel_mode, 0, 2);
        gx9_flash_fel_on_mode_changed();
    }
#endif
}

void gx9_natmenu_defer_ext_save(void)
{
    g_nm_cfg_dirty = 1u;
}

extern void gx9_feat_arm_autosave(void);

/* ONLY flush SD card files in stable idle Live View (NEVER while any menu is open or closing!) */
static void nm_idle_lv_save_tick(uint32_t keys)
{
    static uint16_t s2_holdoff = 0u;
    if ((keys & 0x02u) || p_recording()) {
        s2_holdoff = 300u; /* 3.0s quiet window after Full-Shutter photo capture or video rec */
    } else if (s2_holdoff > 0u) {
        s2_holdoff--;
    }
    if (!g_nm_pos_dirty && !g_nm_cfg_dirty) return;
    if (s2_holdoff > 0u) return;
    if (g_nm_open || gx9_float_is_open() || gx9_waveform_is_dragging() || g_nm_pulse_ticks > 0u || keys != 0u) return;
    if (!p_plain_shooting() || g_plain_stable_ticks < 40u || p_recording()) return;
    if (*(volatile uint8_t *)0x0611D1CCu != 5u) return; /* RTOS SD Drive 0 must be mounted */

    if (g_nm_save_gap > 0u) {
        g_nm_save_gap--;
        return;
    }
    if (g_nm_cfg_dirty) {
        g_nm_cfg_dirty = 0u;
        gx9_ext_save_now();
        gx9_feat_arm_autosave();
        g_nm_save_gap = 6u;
        return;
    }
    if (g_nm_pos_dirty) {
        g_nm_pos_dirty = 0u;
        nm_state_save();
        g_nm_save_gap = 6u;
    }
}

void gx9_natmenu_toast(const char *msg, uint32_t ms)
{
    if (!msg || !*msg) return;
    const char *t = tr(msg);
    int i = 0;
    while (t[i] && i < (int)sizeof(g_nm_toast) - 1) {
        g_nm_toast[i] = t[i];
        i++;
    }
    g_nm_toast[i] = '\0';
    g_nm_toast_until = g_now_ms + (ms ? ms : 1500u);
    g_need_redraw = 1u;
}

int gx9_natmenu_is_open(void)
{
    return (g_nm_open && !g_nm_delegated) ? 1 : 0;
}

int gx9_natmenu_is_peek(void)
{
    return g_nm_peek ? 1 : 0;
}

int gx9_natmenu_owns_osd(void)
{
    return ((g_nm_open && !g_nm_delegated && !g_nm_peek) || g_nm_closing_ticks > 0u) ? 1 : 0;
}

void gx9_natmenu_wifi_suspend(void)
{
    g_nm_open           = 0u;
    g_nm_delegated      = 0u;
    g_nm_peek           = 0u;
    g_nm_closing_ticks  = 0u;
    g_nm_pulse_ticks    = 0u;
    g_nm_swallow        = 0u;
    g_nm_rail_pre_ticks = 0u;
    g_nm_rail_pre_tries = 0u;
    g_nm_handoff_active = 0u;
    g_nm_handoff_phase  = 0u;
    g_nm_handoff_key    = 0u;
    gx9_waveform_cancel_touch();
}

/* ---- Stock Menu RAM + OSD Pixel Signature Verification ---- */

static inline int gx9_stock_menu_ram_open(void)
{
    uint16_t scr = *(volatile uint16_t *)0x05EC0B4Cu;
    /* Exclude plain Live View (0x1001) and plain Playback photo view (0x3001/0x300a),
     * while matching Stock Main Menu in normal mode (0x10bd), Custom 3rd-level (sig2=0x0670),
     * and USB/Setup mode (0x70a2)! */
    if (p_plain_shooting() || scr == 0x3001u || scr == 0x300Au) return 0;
    uint16_t sig2 = *(volatile uint16_t *)GX9_STMENU_SIG2_PA;
    return (*(volatile uint8_t  *)GX9_STMENU_OPEN_PA == 1u) &&
           (*(volatile uint16_t *)GX9_STMENU_SIG1_PA == 0x05EBu) &&
           (sig2 == 0x0530u || sig2 == 0x0670u);
}

static inline int gx9_stock_menu_on_rail(void)
{
    return gx9_stock_menu_ram_open() &&
           (*(volatile uint16_t *)GX9_STMENU_SIG2_PA == 0x0530u) &&
           (*(volatile uint8_t  *)GX9_STMENU_INLIST_PA == 0u) &&
           (*(volatile uint8_t  *)GX9_STMENU_STATE_PA == 27u);
}

/* Compute next synthetic key needed to align underlying stock menu onto (Left Root Rail, target_tab) */
static uint32_t nm_stock_next_step_key(uint8_t target_tab, int play_en)
{
    if (!gx9_stock_menu_ram_open()) return 0u;
    if (!gx9_stock_menu_on_rail()) return K_LEFT;

    uint8_t cur_tab = *(volatile uint8_t *)GX9_STMENU_TAB_PA;
    if (cur_tab == target_tab) return 0u;

    static const uint8_t ring[6] = { 0u, 9u, 1u, 2u, 21u, 3u };
    int n = play_en ? 6 : 5;
    int ci = -1, ti = -1;
    for (int i = 0; i < n; i++) {
        if (ring[i] == cur_tab) ci = i;
        if (ring[i] == target_tab) ti = i;
    }
    if (ci < 0 || ti < 0) {
        return (target_tab == 0u) ? K_DOWN : K_UP;
    }
    int down_steps = (ti - ci + n) % n;
    int up_steps   = (ci - ti + n) % n;
    return (down_steps <= up_steps) ? K_DOWN : K_UP;
}

/* Decode an S9 RLE glyph (from asset_blob_s9) into a raw 0..15 coverage buffer */
static void nm_decode_s9_glyph(const glyph *g, uint8_t *dst_cov)
{
    int total = (int)g->w * (int)g->h;
    const uint8_t *p = asset_blob_s9 + g->off;
    int k = 0;
    while (k < total) {
        uint8_t b = *p++;
        if (b & 0x80u) {
            int r = (int)(b & 0x7fu) + 1;
            while (r-- > 0 && k < total) dst_cov[k++] = 0u;
        } else {
            int r = (int)(b >> 4) + 1;
            uint8_t v = (uint8_t)(b & 0x0fu);
            while (r-- > 0 && k < total) dst_cov[k++] = v;
        }
    }
}

/* Smooth bilinear resampler from 4-bit S9 glyph (0..15) to 8-bit coverage (0..255) */
static void nm_resample_s9_bilinear(const uint8_t *src, int sw, int sh,
                                    uint8_t *dst, int ow, int oh)
{
    for (int dy = 0; dy < oh; dy++) {
        int fy_num = (2 * dy + 1) * sh - oh;
        int y0, y1, wy;
        if (fy_num <= 0) {
            y0 = y1 = 0;
            wy = 0;
        } else if (fy_num >= 2 * oh * (sh - 1)) {
            y0 = y1 = sh - 1;
            wy = 0;
        } else {
            y0 = fy_num / (2 * oh);
            y1 = y0 + 1;
            wy = ((fy_num % (2 * oh)) * 256) / (2 * oh);
        }
        for (int dx = 0; dx < ow; dx++) {
            int fx_num = (2 * dx + 1) * sw - ow;
            int x0, x1, wx;
            if (fx_num <= 0) {
                x0 = x1 = 0;
                wx = 0;
            } else if (fx_num >= 2 * ow * (sw - 1)) {
                x0 = x1 = sw - 1;
                wx = 0;
            } else {
                x0 = fx_num / (2 * ow);
                x1 = x0 + 1;
                wx = ((fx_num % (2 * ow)) * 256) / (2 * ow);
            }
            int v00 = (int)src[y0 * sw + x0] * 17;
            int v01 = (int)src[y0 * sw + x1] * 17;
            int v10 = (int)src[y1 * sw + x0] * 17;
            int v11 = (int)src[y1 * sw + x1] * 17;
            int top = (v00 * (256 - wx) + v01 * wx + 128) >> 8;
            int bot = (v10 * (256 - wx) + v11 * wx + 128) >> 8;
            dst[dy * ow + dx] = (uint8_t)((top * (256 - wy) + bot * wy + 128) >> 8);
        }
    }
}

static void nm_bake_s9_icon_wh(const font *f, int id, int ow, int oh, nm_baked_ic_t *out)
{
    out->w = 0u;
    out->h = 0u;
    if (!f || id < 0 || id >= f->n) return;
    const glyph *g = &f->g[id];
    if (g->w == 0 || g->h == 0 || g->w > 64 || g->h > 48) return;
    if (ow <= 0 || oh <= 0 || ow > 64 || oh > 48) return;

    nm_decode_s9_glyph(g, g_nm_icon_buf);
    nm_resample_s9_bilinear(g_nm_icon_buf, (int)g->w, (int)g->h, out->cov, ow, oh);
    out->w = (uint8_t)ow;
    out->h = (uint8_t)oh;
}

static void nm_bake_s9_icon(const font *f, int id, int scale_pct, nm_baked_ic_t *out)
{
    out->w = 0u;
    out->h = 0u;
    if (!f || id < 0 || id >= f->n) return;
    const glyph *g = &f->g[id];
    if (g->w == 0 || g->h == 0 || g->w > 64 || g->h > 48) return;
    int ow = ((int)g->w * scale_pct + 50) / 100;
    int oh = ((int)g->h * scale_pct + 50) / 100;
    nm_bake_s9_icon_wh(f, id, ow, oh, out);
}

/* Pre-bake 51x38 rail stamp & active rail ✨, all 6 category icons, and O(1) ASCII glyph index once at init */
static void nm_build_stamp_cov(void)
{
    if (g_nm_stamp_ready) return;
    for (int c = 0; c < 128; c++) {
        g_nm_ascii_idx[c] = -1;
    }
    for (int i = 0; i < NM_FONT_NGLYPHS; i++) {
        unsigned cp = g_nm_font_tab[i].cp;
        if (cp < 128u) {
            g_nm_ascii_idx[cp] = (int16_t)i;
        }
    }
    nm_bake_s9_icon_wh(&F_S9IT, S9T_NOVA, NM_STAMP_W, NM_STAMP_H, &g_nm_rail_nova_ic);
    for (int i = 0; i < NM_NCATS; i++) {
        nm_bake_s9_icon(&F_S9IS, g_nm_cats[i].s9_icon, g_nm_cats[i].scale_pct, &g_nm_cat_baked[i]);
    }
    if (g_nm_rail_nova_ic.w == NM_STAMP_W && g_nm_rail_nova_ic.h == NM_STAMP_H) {
        memcpy(g_nm_stamp_cov, g_nm_rail_nova_ic.cov, NM_STAMP_W * NM_STAMP_H);
        g_nm_stamp_ready = 1u;
    }
}

/* Verify that osd_pa actually holds GX9's left root column (black rail + x=117 spine + [↩] arrow) */
static int gx9_stock_rail_visible_on_pa(uint32_t osd_pa)
{
    if (!gx9_stock_menu_ram_open()) return 0;
    if (osd_pa < 0x10000000u || osd_pa >= 0x1E000000u || (osd_pa & 3u) != 0u) return 0;
    if (osd_pa == NOVA_FB0_PA || osd_pa == NOVA_FB1_PA || osd_pa == NOVA_HUD_PA) return 0;

    uint32_t c_base = osd_pa & ~0x10000000u;
    dcache_inval_range(c_base + 16u * GX9_OSD_STRIDE * 4u, 256u);
    dcache_inval_range(c_base + 443u * GX9_OSD_STRIDE * 4u, 256u);
    dcache_inval_range(c_base + 450u * GX9_OSD_STRIDE * 4u, 512u);

    const volatile uint32_t *fb = (const volatile uint32_t *)(unsigned long)c_base;
    /* 1. Top-left of rail (20, 16) must be opaque black */
    uint32_t bg = fb[16u * GX9_OSD_STRIDE + 20u];
    if ((bg & 0xffu) < 0xf0u) return 0;
    if (((bg >> 24) & 0xffu) > 8u || ((bg >> 16) & 0xffu) > 8u || ((bg >> 8) & 0xffu) > 8u) return 0;

    /* 2. 6px vertical rail spine at x=117 must be non-black at y=16 or y=450 */
    uint32_t sp0 = fb[16u * GX9_OSD_STRIDE + 117u];
    uint32_t sp1 = fb[450u * GX9_OSD_STRIDE + 117u];
    uint32_t s0 = ((sp0 >> 24) & 0xffu) + ((sp0 >> 16) & 0xffu) + ((sp0 >> 8) & 0xffu);
    uint32_t s1 = ((sp1 >> 24) & 0xffu) + ((sp1 >> 16) & 0xffu) + ((sp1 >> 8) & 0xffu);
    if (s0 < 70u && s1 < 70u) return 0;

    /* 3. Bottom-left [↩] white return arrow around y=443, x=32..56 */
    int arrow_ok = 0;
    const volatile uint32_t *ar = fb + 443u * GX9_OSD_STRIDE;
    for (uint32_t x = 30u; x <= 58u; x += 2u) {
        uint32_t p = ar[x];
        if (((p >> 24) & 0xffu) >= 160u && ((p >> 16) & 0xffu) >= 160u && ((p >> 8) & 0xffu) >= 160u) {
            arrow_ok = 1;
            break;
        }
    }
    return arrow_ok;
}

static int gx9_stock_play_tab_enabled(uint32_t osd_pa)
{
    if (osd_pa < 0x10000000u || osd_pa >= 0x1E000000u || (osd_pa & 3u) != 0u) return 1;
    uint32_t c_base = osd_pa & ~0x10000000u;
    dcache_inval_range(c_base + 341u * GX9_OSD_STRIDE * 4u, 512u);
    const volatile uint32_t *row = (const volatile uint32_t *)(unsigned long)c_base + 341u * GX9_OSD_STRIDE;
    uint32_t mx = 0u;
    for (uint32_t x = 36u; x <= 84u; x += 3u) {
        uint32_t p = row[x];
        uint32_t r = (p >> 24) & 0xffu, g = (p >> 16) & 0xffu, b = (p >> 8) & 0xffu;
        uint32_t m = (r > g) ? (r > b ? r : b) : (g > b ? g : b);
        if (m > mx) mx = m;
    }
    return (mx >= 80u) ? 1 : 0;
}

/* Stamp inactive gray RGB(100,100,100) NOVA ✨ root icon onto stock menu Plane 6 buffer */
static void gx9_natmenu_stamp_stock_osd(uint32_t osd_pa)
{
    if (!g_nm_stamp_ready) return;
    if (osd_pa == NOVA_FB0_PA || osd_pa == NOVA_FB1_PA || osd_pa == NOVA_HUD_PA) return;
    if (!gx9_stock_rail_visible_on_pa(osd_pa)) return;

    uint32_t c_base = osd_pa & ~0x10000000u;
    const int x0 = NM_NOVA_IC_CX - NM_STAMP_W / 2; /* 35..85 (51px, visible 46px matching stock rail!) */
    const int y0 = 385;                            /* 385..422 (38px, cleanly above [↩] y=425) */

    dcache_inval_range(c_base + (uint32_t)y0 * GX9_OSD_STRIDE * 4u,
                       (uint32_t)NM_STAMP_H * GX9_OSD_STRIDE * 4u);
    uint32_t *fb = (uint32_t *)(unsigned long)c_base;

    /* Quick idempotency check at peak pixel of the big star center (dx=20, dy=21 -> cov=255) */
    uint32_t probe = fb[(uint32_t)(y0 + 21) * GX9_OSD_STRIDE + (uint32_t)(x0 + 20)];
    if (probe == 0x646464ffu && g_nm_stamped_pa == osd_pa) {
        return;
    }

    for (int dy = 0; dy < NM_STAMP_H; dy++) {
        uint32_t *row = fb + (uint32_t)(y0 + dy) * GX9_OSD_STRIDE;
        for (int dx = 0; dx < NM_STAMP_W; dx++) {
            uint8_t cov = g_nm_stamp_cov[dy * NM_STAMP_W + dx];
            if (cov < 8u) continue;
            uint32_t cur = row[x0 + dx];
            uint32_t cr = (cur >> 24) & 0xffu, cg = (cur >> 16) & 0xffu, cb = (cur >> 8) & 0xffu;
            /* Only draw onto black/gray pixels so any active yellow border at y<=388 is never touched */
            if (cr > 16u && (cr != cg || cg != cb)) continue;
            uint32_t gval = ((uint32_t)cov * 100u + 127u) / 255u;
            if (cov >= 245u) gval = 100u; /* exact sentinel 0x646464FF at peak */
            row[x0 + dx] = (gval << 24) | (gval << 16) | (gval << 8) | 0xffu;
        }
    }
    dcache_clean_inval_range(c_base + (uint32_t)y0 * GX9_OSD_STRIDE * 4u,
                             (uint32_t)NM_STAMP_H * GX9_OSD_STRIDE * 4u);
    __asm__ volatile ("dsb sy" ::: "memory");
    g_nm_stamped_pa = osd_pa;
}

static void gx9_natmenu_unstamp_stock_osd(void)
{
    uint32_t osd_pa = g_nm_stamped_pa;
    if (osd_pa < 0x10000000u || osd_pa >= 0x1E000000u || (osd_pa & 3u) != 0u) return;
    g_nm_stamped_pa = 0u;
}

/* Intercept stock Plane-6 commits/fast-flips while NOVA menu is closed:
 * 1. If user pressed MENU while last_on_nova == 1 and our pre-rendered frame is ready,
 *    swap Plane 6 to NOVA immediately on the VERY FIRST stock-menu commit (0-frame stock flash!).
 * 2. Otherwise stamp the inactive gray ✨ 6th root icon onto both Plane-6 field pointers. */
static void gx9_natmenu_on_stock_plane6(uint32_t *p_fb0, uint32_t *p_fb1)
{
    if (!p_fb0) return;
    uint32_t pa0 = *p_fb0;
    if (pa0 == NOVA_FB0_PA || pa0 == NOVA_FB1_PA) {
        if (!g_nm_open && g_nm_closing_ticks > 0u) {
            *p_fb0 = g_nova_cur_fb_pa;
            if (p_fb1) *p_fb1 = g_nova_cur_fb_pa;
            return;
        }
        pa0 = gx9_natmenu_stock_osd_pa();
        *p_fb0 = pa0;
        if (p_fb1) *p_fb1 = pa0;
    }
    gx9_natmenu_note_stock_pa(pa0);
    if (!g_nm_open && g_nm_closing_ticks > 0u) {
        /* While K_FN2 is closing the underlying stock menu to Live View:
         * keep holding our clean NOVA frame over any transitional stock-menu commit,
         * and the VERY FIRST commit where stock commits a clean non-menu Live-View OSD buffer,
         * release Plane 6 atomically on that exact VBlank! */
        if (gx9_stock_rail_visible_on_pa(pa0)) {
            *p_fb0 = g_nova_cur_fb_pa;
            if (p_fb1) *p_fb1 = g_nova_cur_fb_pa;
            return;
        }
        g_nm_closing_ticks = 0u;
        volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
        io->nova_osd_pa = 0u;
        return;
    }
    if (!g_nm_open && g_nm_closing_ticks == 0u && g_nm_pulse_ticks == 0u &&
        !g_nm_stock_vis_prev && g_nm_last_on_nova && g_nm_cur_ready &&
        gx9_stock_rail_visible_on_pa(pa0)) {
        *p_fb0 = g_nova_cur_fb_pa;
        if (p_fb1) *p_fb1 = g_nova_cur_fb_pa;
        g_nm_auto_open_req = 1u;
        return;
    }
    gx9_natmenu_stamp_stock_osd(pa0);
    if (p_fb1 && *p_fb1 != pa0) {
        gx9_natmenu_stamp_stock_osd(*p_fb1);
    }
}

/* ---- Category & Page Item Discovery + Panasonic Linked Dimming ---- */

static item g_nm_verinfo_item = {
    "版本与机身信息", IT_SUB, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

static item *nm_find_tab_item(const page *const *tabs, int ntabs, const char *label)
{
    if (!tabs || !label) return 0;
    for (int t = 0; t < ntabs; t++) {
        const page *p = tabs[t];
        if (!p) continue;
        for (int i = 0; i < p->n; i++) {
            item *it = &p->items[i];
            if (it->type != IT_HEADER && it->label && strcmp(it->label, label) == 0) {
                return it;
            }
        }
    }
    return 0;
}

static void nm_push_item_by_label(const page *const *tabs, int ntabs, const char *label)
{
    item *it = nm_find_tab_item(tabs, ntabs, label);
    if (it && g_nm_nitems < NM_MAX_ITEMS) {
        g_nm_items[g_nm_nitems++] = it;
    }
}

/* Panasonic native parent->child linked dimming (grayed out + informative toast when parent is OFF) */
static int nm_item_is_disabled(const item *it, const char **reason_out)
{
    if (reason_out) *reason_out = 0;
    if (!it) return 1;
    if (it->flags & FL_RESEARCH) {
        if (reason_out) *reason_out = "Not available yet: still being researched";
        return 1;
    }
    if (it->val == &gx9_nd_align_mode && gx9_nd_choice == 0) {
        if (reason_out) *reason_out = "请先开启数字 ND";
        return 1;
    }
    if (it->val == &cfg.guide_dim && cfg.guides == 0) {
        if (reason_out) *reason_out = "请先开启画幅框线";
        return 1;
    }
    if (it->val == &cfg.sscan_hz && cfg.sscan == 0) {
        if (reason_out) *reason_out = "请先开启同频扫描";
        return 1;
    }
    if (it->val == &cfg.film_var &&
        (gx9_recipe_idx != 0 || !feat_film_is_lut(cfg.look) || feat_film_nvar(cfg.look) <= 0)) {
        if (reason_out) *reason_out = "当前胶片无可选变体";
        return 1;
    }
    return 0;
}

static void nm_rebuild_items(void)
{
    gx9_sync_ui_modes_from_hw();
    g_nm_nitems = 0;
    if (g_nm_depth <= 0) return;

    const nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
    if (lv->pg != 0) {
        const page *p = lv->pg;
        for (int i = 0; i < p->n && g_nm_nitems < NM_MAX_ITEMS; i++) {
            item *it = &p->items[i];
            if (it->type == IT_HEADER) continue;
            g_nm_items[g_nm_nitems++] = it;
        }
        return;
    }

    int ntabs = 0;
    const page *const *tabs = menu_pages(&ntabs);
    if (!tabs || ntabs <= 0) return;

    switch (lv->cat_kind) {
    case 0u: { /* 1. 色彩与胶片 (8 items = exact 1 single page!) */
        static const char *const k_cat0[] = {
            "Look", "Live LUT", "胶片配方", "Strength",
            "Film variant", "Film WB", "WB warmth", "WB tint"
        };
        for (unsigned i = 0; i < sizeof(k_cat0) / sizeof(k_cat0[0]); i++) {
            nm_push_item_by_label(tabs, ntabs, k_cat0[i]);
        }
        break;
    }
    case 1u: { /* 2. 影调与颗粒 (11 pure image-quality items, submenus grouped neatly at top) */
        static const char *const k_cat1[] = {
            "Tone tuner", "Colour mixer", "分离色调", "Cinelike 电影曲线",
            "黑白滤镜", "Grain (photos)", "高感颗粒减弱",
            "Texture (video / live)", "有机画质", "JPEG 画质", "锁定色温"
        };
        for (unsigned i = 0; i < sizeof(k_cat1) / sizeof(k_cat1[0]); i++) {
            nm_push_item_by_label(tabs, ntabs, k_cat1[i]);
        }
        break;
    }
    case 2u: { /* 3. 视频与码率 (8 items = exact 1 single page!) */
        const page *pv = (ntabs > 1) ? tabs[1] : 0;
        if (pv) {
            for (int i = 0; i < pv->n && g_nm_nitems < NM_MAX_ITEMS; i++) {
                item *it = &pv->items[i];
                if (it->type != IT_HEADER) g_nm_items[g_nm_nitems++] = it;
            }
        }
        break;
    }
    case 3u: { /* 4. 曝光与快门 (Exposure + Sim ND + Valley Shutter + Flash Suite + Auto ISO + Exposure Offset) */
        static const char *const k_cat3[] = {
            "Exposure comp. in M", "高光保护", "数字 ND", "ND 对齐", "波谷快门",
            "Min. shutter speed",
#ifdef GX9_FLASH_ENH
            "内闪单次预闪", "闪光曝光锁",
#endif
            "ISO Auto min. (photo)",
            "ISO Auto max. (photo)", "ISO Auto max. (video)", "Exposure offset adjust"
        };
        for (unsigned i = 0; i < sizeof(k_cat3) / sizeof(k_cat3[0]); i++) {
            nm_push_item_by_label(tabs, ntabs, k_cat3[i]);
        }
        break;
    }
    case 4u: { /* 5. 取景辅助与显示 (Frame Guides + Shake HUD + Live Waveform + Screen Overlays + Night Mode) */
        static const char *const k_cat4[] = {
            "Frame guide", "Outside the frame", "Safe area", "构图辅助线",
            "半按手抖提示", "实时波形图", "电池电量显示", "Status chip in live view",
            "Red frame while recording", "静音快门闪框",
            "极简水平仪", "直方图半高", "Night mode"
        };
        for (unsigned i = 0; i < sizeof(k_cat4) / sizeof(k_cat4[0]); i++) {
            nm_push_item_by_label(tabs, ntabs, k_cat4[i]);
        }
        break;
    }
    case 5u: { /* 6. 操作与系统 (Shortcuts + Lock + Boot Defaults + USB + Language + Reset + Version Info) */
        static const char *const k_cat5[] = {
            "快捷浮窗", "原图对比", "防误触锁屏",
            "开机默认状态", "保存当前为开机默认", "恢复开机默认",
            "USB 连接模式", "Language", "Reset NOVA settings"
        };
        for (unsigned i = 0; i < sizeof(k_cat5) / sizeof(k_cat5[0]); i++) {
            nm_push_item_by_label(tabs, ntabs, k_cat5[i]);
        }
        if (g_nm_nitems < NM_MAX_ITEMS) {
            g_nm_items[g_nm_nitems++] = &g_nm_verinfo_item;
        }
        break;
    }
    default:
        break;
    }
}

/* Format right-side value string for any NOVA item in Panasonic stock menu style */
static void nm_item_value_str(item *it, char *out, int cap)
{
    out[0] = '\0';
    if (!it || cap < 2) return;
    /* Panasonic stock menu rule: sub-menu entries (IT_SUB) open a next-level page and never show right-side status */
    if (it->type == IT_SUB) return;
    int en = (i18n_lang() == 1);

    /* Film variant shows "--" when current film has no multiple scan variants */
    if (it->val == &cfg.film_var) {
        if (gx9_recipe_idx != 0 || !feat_film_is_lut(cfg.look) || feat_film_nvar(cfg.look) <= 0) {
            strcpy(out, "--");
            return;
        }
        const char *vn = cfg.film_var ? feat_film_var_name(cfg.look, cfg.film_var) : tr("Canonical");
        strncpy(out, vn ? vn : "--", (size_t)(cap - 1));
        out[cap - 1] = '\0';
        return;
    }

    if (it->info) {
        const char *inf = it->info(it);
        if (inf && *inf) {
            const char *t = tr(inf);
            if (strcmp(inf, "Off") == 0 || strcmp(inf, "OFF") == 0 || strcmp(inf, "关闭") == 0) t = "OFF";
            else if (strcmp(inf, "On") == 0 || strcmp(inf, "ON") == 0 || strcmp(inf, "Active") == 0) t = "ON";
            strncpy(out, t, (size_t)(cap - 1));
            out[cap - 1] = '\0';
            return;
        }
    }

    switch (it->type) {
    case IT_TOGGLE: {
        int on = (it->val && *it->val) ? 1 : 0;
        strcpy(out, on ? "ON" : "OFF");
        break;
    }
    case IT_CHOICE: {
        if (it->choices && it->nch > 0) {
            int idx = it->val ? nm_clamp(*it->val, 0, it->nch - 1) : 0;
            const char *raw = it->choices[idx] ? it->choices[idx] : "";
            const char *t = tr(raw);
            if (strcmp(raw, "Off") == 0 || strcmp(raw, "OFF") == 0 || strcmp(raw, "关闭") == 0) t = "OFF";
            else if (strcmp(raw, "On") == 0 || strcmp(raw, "ON") == 0) t = "ON";
            else if (strcmp(raw, "AUTO (200)") == 0 || strcmp(raw, "AUTO (3200)") == 0) t = "AUTO";
            else if (!en && strcmp(raw, "Black") == 0) t = "全黑";
            else if (!en && strcmp(raw, "90% (action)") == 0) t = "90%";
            else if (!en && strcmp(raw, "80% (title)") == 0) t = "80%";
            strncpy(out, t, (size_t)(cap - 1));
            out[cap - 1] = '\0';
        }
        break;
    }
    case IT_INT: {
        int v = it->val ? *it->val : 0;
        char num[16];
        int pos = 0;
        if (v > 0 && it->min < 0) num[pos++] = '+';
        fmt_int(num + pos, v);
        strncpy(out, num, (size_t)(cap - 1));
        out[cap - 1] = '\0';
        if (it->unit && *it->unit) {
            size_t cur = strlen(out);
            if (cur + strlen(it->unit) + 1 < (size_t)cap) {
                s_cat(out, it->unit);
            }
        }
        break;
    }
    default:
        break;
    }
}

/* Live summary shown on the right side of the 8 second-level category rows */
static void nm_cat_summary_str(int cat_idx, char *out, int cap)
{
    out[0] = '\0';
    if (cap < 8) return;
    switch (cat_idx) {
    case 0: /* 胶片模拟与 LUT */
        if (gx9_recipe_idx > 0) {
            strncpy(out, gx9_recipe_name(), (size_t)(cap - 1));
        } else if (cfg.look > 0) {
            strncpy(out, look_get(cfg.look)->name, (size_t)(cap - 1));
        } else if (cfg.lut > 0 && cfg.lut <= n_luts) {
            strncpy(out, lut_name[cfg.lut - 1], (size_t)(cap - 1));
        } else {
            strcpy(out, "OFF");
        }
        out[cap - 1] = '\0';
        break;
    case 1: /* 色调与颗粒画质 */
        if (cfg.cinelike || tone_active() || cfg.grain > 1 || gx9_organic_iq > 0 || gx9_bw_filter > 0) {
            strcpy(out, "ON");
        }
        break;
    case 2: /* 视频与码率 */
        if (cfg.open_gate) strcpy(out, "4:3 30p");
        else if (cfg.c24) strcpy(out, "24.00p");
        else if (cfg.br4k > 0 || gx9_brfhd > 0 || cfg.rec_limit_off) strcpy(out, "ON");
        break;
    case 3: /* 曝光与数字 ND */
        if (gx9_nd_choice > 0) {
            static const char *const nds[] = { "OFF", "ND2", "ND4", "ND6", "ND8" };
            strcpy(out, nds[nm_clamp(gx9_nd_choice, 0, 4)]);
        } else if (gx9_hl_protect > 0 || cfg.ecm) {
            strcpy(out, "ON");
        }
        break;
    case 4: /* 取景辅助与框线 */
        if (cfg.guides > 0 || gx9_comp_guide > 0 || gx9_batt_hud > 0 || gx9_waveform_on > 0) strcpy(out, "ON");
        break;
    case 5: /* 界面与夜间模式 */
        strcpy(out, (i18n_lang() == 1) ? "EN" : "中文");
        break;
    case 7: /* 关于与机身信息 */
        strcpy(out, "V1.0.2D");
        break;
    default:
        break;
    }
}

/* ---- Opening, Closing & Navigating the Panasonic-Styled NOVA Menu ---- */

void gx9_natmenu_on_reset(void)
{
    menu_touch_on = 1;
    cfg.touch = 1;
    cfg.open_combo = 0;
    ui_lut_strength = cfg.look_strength;
    gx9_waveform_on = 0;
    g_nm_boot_wf_enc = 0u;
    gx9_waveform_reset_pos();
    gx9_waveform_withdraw();
#ifdef GX9_FLASH_ENH
    gx9_single_preflash   = 1;
    gx9_fel_mode          = 1;
    g_nm_boot_flash_valid = 0u;
    g_nm_boot_single_pf   = 1u;
    g_nm_boot_fel_mode    = 1u;
    gx9_flash_fel_unlock(1);
    gx9_flash_fel_on_mode_changed();
#endif
    if (g_nm_open) {
        g_nm_last_on_nova = 1u;
        nm_rebuild_items();
    } else {
        g_nm_last_on_nova = 0u;
        g_nm_cat_sel = 0;
        g_nm_saved_depth = 0u;
        g_nm_saved_sel = 0;
    }
    nm_mark_pos_dirty();
}

static uint32_t gx9_natmenu_render_to_backbuf(void);

void gx9_natmenu_init(void)
{
    /* Zero both dedicated 1280x480 Plane-6 menu buffers across full 1280 stride once at boot
     * so x=864..1279 padding and pre-open backbuffers never contain cold-boot DDR garbage! */
    uint32_t fb0_c = NOVA_FB0_PA & ~0x10000000u;
    uint32_t fb1_c = NOVA_FB1_PA & ~0x10000000u;
    memset((void *)(unsigned long)fb0_c, 0, GX9_OSD_STRIDE * GX9_OSD_H * 4u);
    memset((void *)(unsigned long)fb1_c, 0, GX9_OSD_STRIDE * GX9_OSD_H * 4u);
    dcache_clean_inval_range(fb0_c, GX9_OSD_STRIDE * GX9_OSD_H * 4u);
    dcache_clean_inval_range(fb1_c, GX9_OSD_STRIDE * GX9_OSD_H * 4u);
    gx9_natmenu_note_stock_pa(GX9_OSD_FRONT_PTR);

    g_band(g_band_buf, 0, 48);
    g_noclip();
    nm_build_stamp_cov();
    menu_touch_on = 1;
    cfg.touch = 1;
    cfg.open_combo = 0;
    ui_lut_strength = cfg.look_strength;
    g_nm_open = 0u;
    g_nm_delegated = 0u;
    g_nm_over_stock = 0u;
    g_nm_peek = 0u;
    g_nm_closing_ticks = 0u;
    g_nm_auto_open_req = 0u;
    g_nm_rail_pre_ticks = 0u;
    g_nm_rail_pre_tries = 0u;
    g_nm_handoff_active = 0u;
    g_nm_handoff_phase  = 0u;
    g_nm_handoff_key    = 0u;
    g_nm_focus = NM_F_CAT;
    g_nm_cat_sel = 0;
    g_nm_depth = 0;
    g_nm_ov = NM_OV_NONE;
    g_nm_stock_vis_prev = 0u;
    g_nm_fb_rail_tag[0] = 0u;
    g_nm_fb_rail_tag[1] = 0u;
    g_nm_gcache_dirty = 1u;
    nm_state_load();

    /* Pre-render initial NOVA frame into NOVA_FB0_PA in background so the very first
     * MENU open after cold boot switches at 0 ms with zero stock-menu flash! */
    if (g_nm_saved_depth == 1u) {
        g_nm_stk[0].pg = 0;
        g_nm_stk[0].cat_kind = (uint8_t)nm_clamp(g_nm_cat_sel, 0, NM_NCATS - 1);
        g_nm_depth = 1;
        nm_rebuild_items();
        g_nm_stk[0].sel = (int16_t)((g_nm_nitems > 0) ? nm_clamp(g_nm_saved_sel, 0, g_nm_nitems - 1) : 0);
        g_nm_focus = NM_F_LIST;
    }
    g_nova_cur_fb_pa = gx9_natmenu_render_to_backbuf();
    g_nm_cur_ready = 1u;
    g_nm_depth = 0;
    g_nm_focus = NM_F_CAT;
}

void gx9_natmenu_open(int over_stock, int focus_mode)
{
    if (gx9_float_is_open()) {
        fl_close();
    }
    g_nm_closing_ticks = 0u;
    g_nm_auto_open_req = 0u;
    g_nm_rail_pre_ticks = 0u;
    g_nm_rail_pre_tries = 0u;
    g_nm_handoff_active = 0u;
    g_nm_handoff_phase  = 0u;
    g_nm_handoff_key    = 0u;
    g_nm_delegated = 0u;
    g_nm_over_stock = over_stock ? 1u : 0u;
    g_nm_peek = 0u;
    g_nm_ov = NM_OV_NONE;
    g_nm_rep_dir = 0;
    g_nm_rep_cnt = 0u;
    g_nm_drag_slider = 0u;
    g_nm_tp_arm = 0u;
    g_nm_tp_drag = 0u;
    if (focus_mode == NM_F_RAIL) {
        g_nm_focus = NM_F_RAIL;
        g_nm_depth = 0;
    } else if (g_nm_saved_depth == 1u) {
        g_nm_stk[0].pg = 0;
        g_nm_stk[0].cat_kind = (uint8_t)nm_clamp(g_nm_cat_sel, 0, NM_NCATS - 1);
        g_nm_depth = 1;
        nm_rebuild_items();
        g_nm_stk[0].sel = (int16_t)((g_nm_nitems > 0) ? nm_clamp(g_nm_saved_sel, 0, g_nm_nitems - 1) : 0);
        g_nm_focus = NM_F_LIST;
    } else {
        g_nm_depth = 0;
        g_nm_focus = NM_F_CAT;
    }
    if (g_nm_last_on_nova != 1u) {
        g_nm_last_on_nova = 1u;
        nm_mark_pos_dirty();
    }

    /* Render complete first frame BEFORE exposing g_nm_open = 1u to AVIO VSync task! */
    uint32_t target_pa = gx9_natmenu_render_to_backbuf();
    g_nova_cur_fb_pa = target_pa;
    g_nm_cur_ready = 1u;
    __asm__ volatile ("dsb sy" ::: "memory");

    g_nm_open = 1u;
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    io->nova_osd_pa = target_pa;
    gx9_natmenu_commit_plane6_hw(target_pa);
    g_need_redraw = 0u;
}

void gx9_natmenu_close(int handback_stock, uint32_t swallow_keys)
{
    int was_over_stock = g_nm_over_stock;
    nm_snapshot_cursor();
    if (handback_stock) {
        /* Switching back to a stock tab (📷..▶): remember that user is now on stock tab! */
        if (g_nm_last_on_nova != 0u) {
            g_nm_last_on_nova = 0u;
        }
        g_nm_pos_dirty = 1u;
    } else {
        /* Closing menu to Live View (Fn2 / [↩] / Shutter): remember NOVA tab & cursor! */
        if (g_nm_last_on_nova != 1u) {
            g_nm_last_on_nova = 1u;
        }
        g_nm_pos_dirty = 1u;
    }
    g_nm_open = 0u;
    g_nm_delegated = 0u;
    g_nm_over_stock = 0u;
    g_nm_peek = 0u;
    g_nm_ov = NM_OV_NONE;
    g_nm_depth = 0;
    g_nm_rep_dir = 0;
    g_nm_rep_cnt = 0u;
    g_nm_drag_slider = 0u;
    g_nm_tp_arm = 0u;
    g_nm_tp_drag = 0u;
    g_nm_auto_open_req = 0u;
    g_nm_rail_pre_ticks = 0u;
    g_nm_rail_pre_tries = 0u;
    g_nm_handoff_active = 0u;
    g_nm_handoff_phase  = 0u;
    g_nm_handoff_key    = 0u;

    if (swallow_keys) {
        g_nm_swallow |= swallow_keys;
    }

    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (was_over_stock && !handback_stock) {
        /* Exiting completely to Live View: hold steady NOVA frame on Plane 6 for the 2-4 ticks
         * while K_FN2 closes the underlying stock menu, until stock commits Live-View OSD! */
        g_nm_closing_ticks = 18u;
        g_nm_pulse_key = K_FN2;
        g_nm_pulse_ticks = 6u;
        g_nm_swallow = 0u;
    } else {
        g_nm_closing_ticks = 0u;
        io->nova_osd_pa = 0u;
        uint32_t stock_pa = gx9_natmenu_stock_osd_pa();
        if (handback_stock) {
            gx9_natmenu_stamp_stock_osd(stock_pa);
        }
        __asm__ volatile ("dsb sy" ::: "memory");
        gx9_natmenu_commit_plane6_hw(stock_pa);
        if (!was_over_stock && g_plain_stable_ticks >= 25u) {
            update_closed_hud(1);
        }
    }
}

static void nm_enter_cat(int cat_idx)
{
    g_nm_cat_sel = nm_clamp(cat_idx, 0, NM_NCATS - 1);
    g_nm_stk[0].pg = 0;
    g_nm_stk[0].cat_kind = (uint8_t)g_nm_cat_sel;
    g_nm_stk[0].sel = 0;
    g_nm_depth = 1;
    g_nm_focus = NM_F_LIST;
    g_nm_ov = NM_OV_NONE;
    nm_rebuild_items();
    nm_mark_pos_dirty();
    g_need_redraw = 1u;
}

static void nm_push_subpage(const page *sub)
{
    if (!sub || g_nm_depth >= NM_MAX_DEPTH) return;
    /* Refresh dynamic Look / LUT browsers in case LUTs changed */
    if (strcmp(sub->title, "Look library") == 0 || strcmp(sub->title, "Live LUT library") == 0) {
        pages_luts_changed();
    }
    g_nm_stk[g_nm_depth].pg = sub;
    g_nm_stk[g_nm_depth].cat_kind = 0xffu;
    g_nm_stk[g_nm_depth].sel = 0;
    g_nm_depth++;
    g_nm_focus = NM_F_LIST;
    g_nm_ov = NM_OV_NONE;
    nm_rebuild_items();

    /* Pre-select active folder group in Look / Live LUT libraries, or active item inside group/recipe page */
    if (g_nm_nitems > 0) {
        nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
        int found = 0;
        if (strcmp(sub->title, "Look library") == 0 && !gx9_recipe_idx && cfg.look > 0) {
            for (int g = 1; g < g_nm_nitems && !found; g++) {
                item *git = g_nm_items[g];
                if (git && git->type == IT_SUB && git->sub) {
                    for (int k = 0; k < git->sub->n; k++) {
                        if (git->sub->items[k].min == cfg.look) {
                            lv->sel = (int16_t)g;
                            found = 1;
                            break;
                        }
                    }
                }
            }
        } else if (strcmp(sub->title, "Live LUT library") == 0 && !gx9_recipe_idx && cfg.lut > 0) {
            for (int g = 1; g < g_nm_nitems && !found; g++) {
                item *git = g_nm_items[g];
                if (git && git->type == IT_SUB && git->sub) {
                    for (int k = 0; k < git->sub->n; k++) {
                        if (git->sub->items[k].min == cfg.lut) {
                            lv->sel = (int16_t)g;
                            found = 1;
                            break;
                        }
                    }
                }
            }
        }
        if (!found) {
            for (int i = 0; i < g_nm_nitems; i++) {
                item *it = g_nm_items[i];
                if (it && it->info) {
                    const char *inf = it->info(it);
                    if (inf && strcmp(inf, "Active") == 0) {
                        lv->sel = (int16_t)i;
                        break;
                    }
                }
            }
        }
    }
    g_need_redraw = 1u;
}

static void nm_pop_level(void)
{
    if (g_nm_ov != NM_OV_NONE) {
        if (g_nm_ov == NM_OV_INT && g_nm_ov_it && g_nm_ov_it->val) {
            if (*g_nm_ov_it->val != g_nm_ov_orig) {
                *g_nm_ov_it->val = g_nm_ov_orig;
                if (g_nm_ov_it->changed) g_nm_ov_it->changed(g_nm_ov_it);
            }
        }
        g_nm_ov = NM_OV_NONE;
        g_nm_peek = 0u;
        g_need_redraw = 1u;
        return;
    }
    if (g_nm_depth > 1) {
        g_nm_depth--;
        nm_rebuild_items();
        nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
        if (lv->sel >= g_nm_nitems) lv->sel = (int16_t)(g_nm_nitems > 0 ? g_nm_nitems - 1 : 0);
        g_need_redraw = 1u;
        return;
    }
    if (g_nm_depth == 1) {
        g_nm_depth = 0;
        g_nm_saved_depth = 0u;
        g_nm_saved_sel = 0;
        g_nm_focus = NM_F_CAT;
        nm_mark_pos_dirty();
        g_need_redraw = 1u;
        return;
    }
    gx9_natmenu_close(0, K_FN2 | K_MENU);
}

static void nm_sync_ov_scroll(void)
{
    const int vis = 7;
    if (g_nm_ov_n <= vis) {
        g_nm_ov_scroll = 0;
        return;
    }
    if (g_nm_ov_sel < g_nm_ov_scroll) g_nm_ov_scroll = g_nm_ov_sel;
    if (g_nm_ov_sel >= g_nm_ov_scroll + vis) g_nm_ov_scroll = g_nm_ov_sel - vis + 1;
    if (g_nm_ov_scroll > g_nm_ov_n - vis) g_nm_ov_scroll = g_nm_ov_n - vis;
    if (g_nm_ov_scroll < 0) g_nm_ov_scroll = 0;
}

static void nm_activate_item(item *it)
{
    if (!it) return;
    if (it == &g_nm_verinfo_item) {
        g_nm_ov = NM_OV_VERINFO;
        g_nm_ov_it = it;
        g_need_redraw = 1u;
        return;
    }
    const char *dis_msg = 0;
    if (nm_item_is_disabled(it, &dis_msg)) {
        if (dis_msg) gx9_natmenu_toast(dis_msg, 1600u);
        return;
    }
    switch (it->type) {
    case IT_TOGGLE:
        if (!it->val) return;
        g_nm_ov = NM_OV_CHOICE;
        g_nm_ov_it = it;
        g_nm_ov_is_tog = 1u;
        g_nm_ov_is_fvar = 0u;
        g_nm_ov_n = 2; /* row 0 = ON, row 1 = OFF (exact Panasonic stock order!) */
        g_nm_ov_sel = (*it->val) ? 0 : 1;
        g_nm_ov_scroll = 0;
        g_need_redraw = 1u;
        break;
    case IT_CHOICE:
        if (!it->val || !it->choices || it->nch <= 0) return;
        gx9_sync_ui_modes_from_hw();
        g_nm_ov = NM_OV_CHOICE;
        g_nm_ov_it = it;
        g_nm_ov_is_tog = 0u;
        g_nm_ov_is_fvar = 0u;
        g_nm_ov_n = it->nch;
        g_nm_ov_sel = nm_clamp(*it->val, 0, it->nch - 1);
        g_nm_ov_scroll = 0;
        nm_sync_ov_scroll();
        g_need_redraw = 1u;
        break;
    case IT_INT:
        if (!it->val) return;
        /* Film variant: open Panasonic vertical list popup of named scan variants instead of 0..4 numeric slider! */
        if (it->val == &cfg.film_var) {
            int nvar = feat_film_is_lut(cfg.look) ? feat_film_nvar(cfg.look) : 0;
            if (nvar <= 0) {
                gx9_natmenu_toast("当前胶片无可选变体", 1600u);
                return;
            }
            g_nm_ov = NM_OV_CHOICE;
            g_nm_ov_it = it;
            g_nm_ov_is_tog = 0u;
            g_nm_ov_is_fvar = 1u;
            g_nm_ov_n = nvar + 1;
            g_nm_ov_sel = nm_clamp(*it->val, 0, nvar);
            g_nm_ov_scroll = 0;
            nm_sync_ov_scroll();
            g_need_redraw = 1u;
            break;
        }
        g_nm_ov = NM_OV_INT;
        g_nm_ov_it = it;
        g_nm_ov_orig = *it->val;
        g_need_redraw = 1u;
        break;
    case IT_SUB:
        if (it->sub) nm_push_subpage(it->sub);
        break;
    case IT_ACTION:
        if (it->flags & FL_DANGER) {
            g_nm_ov = NM_OV_CONFIRM;
            g_nm_ov_it = it;
            g_nm_ov_sel = 1; /* Default safely to "否 / No" */
            g_need_redraw = 1u;
        } else if (it->changed) {
            it->changed(it);
            nm_mark_dirty();
            g_need_redraw = 1u;
        }
        break;
    default:
        break;
    }
}

static void nm_commit_choice(int sel)
{
    item *it = g_nm_ov_it;
    uint8_t is_tog = g_nm_ov_is_tog;
    uint8_t is_fvar = g_nm_ov_is_fvar;
    int max_n = g_nm_ov_n;
    g_nm_ov = NM_OV_NONE;
    g_nm_ov_is_fvar = 0u;
    if (!it || !it->val) {
        g_need_redraw = 1u;
        return;
    }
    if (is_tog) {
        int want = (sel == 0) ? 1 : 0; /* 0 = ON, 1 = OFF */
        if (*it->val != want) {
            *it->val = want;
            if (it->changed) it->changed(it);
            nm_mark_dirty();
        }
    } else if (is_fvar) {
        if (sel >= 0 && sel < max_n && *it->val != sel) {
            *it->val = sel;
            if (it->changed) it->changed(it);
            nm_mark_dirty();
        }
    } else if (sel >= 0 && sel < it->nch) {
        if (*it->val != sel) {
            *it->val = sel;
            if (it->changed) it->changed(it);
            nm_mark_dirty();
        }
    }
    g_need_redraw = 1u;
}

static void nm_step_int(int dir)
{
    item *it = g_nm_ov_it;
    if (!it || !it->val) return;
    int st = it->step ? it->step : 1;
    int nv = nm_clamp(*it->val + dir * st, it->min, it->max);
    if (nv != *it->val) {
        *it->val = nv;
        if (it->changed) it->changed(it);
        nm_mark_dirty();
        g_need_redraw = 1u;
    }
}

static void nm_set_int_from_x(int x864)
{
    item *it = g_nm_ov_it;
    if (!it || !it->val) return;
    const int tx = 276, tw = 378;
    int k = nm_clamp(x864 - tx, 0, tw);
    int range = it->max - it->min;
    if (range <= 0) return;
    int st = it->step ? it->step : 1;
    int raw = it->min + (range <= 400000 ? (k * range + tw / 2) / tw : (range / tw) * k);
    int snapped = it->min + ((raw - it->min + st / 2) / st) * st;
    snapped = nm_clamp(snapped, it->min, it->max);
    if (snapped != *it->val) {
        *it->val = snapped;
        if (it->changed) it->changed(it);
        nm_mark_dirty();
        g_need_redraw = 1u;
    }
}

static void nm_move_vertical(int dir)
{
    if (g_nm_ov == NM_OV_CHOICE) {
        if (g_nm_ov_n <= 0) return;
        g_nm_ov_sel = (g_nm_ov_sel + dir + g_nm_ov_n) % g_nm_ov_n;
        nm_sync_ov_scroll();
        g_need_redraw = 1u;
        return;
    }
    if (g_nm_ov == NM_OV_CONFIRM) {
        g_nm_ov_sel = (g_nm_ov_sel == 0) ? 1 : 0;
        g_need_redraw = 1u;
        return;
    }
    if (g_nm_ov == NM_OV_INT) {
        nm_step_int(-dir); /* UP increases, DOWN decreases */
        return;
    }
    if (g_nm_focus == NM_F_CAT) {
        g_nm_cat_sel = (g_nm_cat_sel + dir + NM_NCATS) % NM_NCATS;
        g_nm_saved_depth = 0u;
        g_nm_saved_sel = 0;
        nm_mark_pos_dirty();
        g_need_redraw = 1u;
        return;
    }
    if (g_nm_focus == NM_F_LIST && g_nm_depth > 0 && g_nm_nitems > 0) {
        nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
        lv->sel = (int16_t)((lv->sel + dir + g_nm_nitems) % g_nm_nitems);
        if (g_nm_depth == 1) nm_mark_pos_dirty();
        g_need_redraw = 1u;
    }
}

/* ---- Touchscreen Hook Filter & Handler (864x480 native coordinates) ---- */

int gx9_natmenu_filter_touch(const uint16_t *ev, int ev_ok, int x864, int y480, uint16_t st)
{
    if (g_nm_delegated || menu_is_open()) return 0;

    /* If stock firmware already holds an active touch press, let its release complete cleanly */
    if (g_tp_fw_down && st != 1u) {
        return 0;
    }

    if (!g_nm_open) {
        /* While real GX9 stock menu left rail is visible, intercept tap on NOVA ✨ root icon */
        if (st == 1u && x864 >= 0 && x864 <= 122 && y480 >= NM_CUT_Y0 && y480 <= NM_CUT_Y1 &&
            gx9_stock_rail_visible_on_pa(GX9_OSD_FRONT_PTR)) {
            if (ev_ok) {
                GX9_EVM_FREE(ev);
                g_tp_evm_freed++;
                *(volatile uint32_t *)(NOVA_IO_MBOX_PA + 76u) = g_tp_evm_freed;
            }
            g_tp_fw_down = 0u;
            g_tp_nova_hold = 1u;
            g_nm_touch_open_req = 1u;
            return 1; /* Swallowed by NOVA: opens natmenu on next tick */
        }
        return 0;
    }

    /* natmenu IS open: check if user tapped one of the 6 stock root icons (📷..▶)
     * or top-level [↩] while stock menu is underneath -> instant 1-tap handoff to stock firmware! */
    if (st == 1u && g_nm_over_stock && g_nm_ov == NM_OV_NONE) {
        int hit_stock_tab = (x864 >= 0 && x864 <= 122 && y480 >= 33 && y480 < NM_CUT_Y0);
        int hit_top_back  = (g_nm_depth == 0 && x864 >= 0 && x864 <= 96 && y480 >= 424);
        if (hit_stock_tab || hit_top_back) {
            /* Keep last_on_nova = 1 when tapping [↩] to exit menu; set 0 when switching to a stock tab */
            gx9_natmenu_close(hit_stock_tab ? 1 : 0, 0u);
            g_nm_pulse_ticks = 0u; /* Stock [↩] tap closes stock menu directly without extra K_FN2 pulse */
            g_tp_nova_hold = 0u;
            g_tp_fw_down = 1u;
            GX9_TOUCH_DISPATCH(ev);
            return 2; /* Forwarded directly to GX9 stock firmware! */
        }
    }

    /* Otherwise natmenu consumes this touch event via g_tp_q */
    if (ev_ok) {
        GX9_EVM_FREE(ev);
        g_tp_evm_freed++;
        *(volatile uint32_t *)(NOVA_IO_MBOX_PA + 76u) = g_tp_evm_freed;
    }
    if (st == 1u || st == 2u || st == 3u) {
        int cx = nm_clamp(x864, 0, NM_W - 1);
        int cy = nm_clamp(y480, 0, NM_H - 1);
        uint32_t packed = ((uint32_t)(st & 3u) << 24) |
                          ((uint32_t)(cx & 0xfff) << 12) |
                          (uint32_t)(cy & 0xfff);
        uint8_t used = (uint8_t)((g_tp_head - g_tp_tail) & 63u);
        uint8_t limit = (st == 3u) ? 62u : 63u;
        if (used < limit) {
            g_tp_q[g_tp_head] = packed;
            __asm__ volatile ("dmb ish" ::: "memory");
            g_tp_head = (uint8_t)((g_tp_head + 1u) & 63u);
        }
    }
    g_tp_nova_hold = (st == 1u || st == 3u) ? 1u : 0u;
    return 1;
}

void gx9_natmenu_touch(int x864, int y480, int st)
{
    if (!g_nm_open || g_nm_delegated) return;

    if (st == 2) {
        g_nm_drag_slider = 0u;
        if (g_nm_tp_arm && !g_nm_tp_drag) {
            g_nm_tp_arm = 0u;
            if (g_nm_ov == NM_OV_CHOICE) {
                int vis = (g_nm_ov_n < 7) ? g_nm_ov_n : 7;
                int rh = 52;
                int ph = vis * rh + 8;
                int px = 412, pw = 370;
                int py = (NM_H - ph) / 2;
                int tx = pw - (g_nm_ov_n > 7 ? 30 : 0);
                if (x864 >= px && x864 < px + tx && y480 >= py + 4 && y480 < py + 4 + vis * rh) {
                    int r = (y480 - (py + 4)) / rh;
                    int idx = g_nm_ov_scroll + r;
                    if (idx >= 0 && idx < g_nm_ov_n) {
                        g_nm_ov_sel = idx;
                        nm_commit_choice(idx);
                    }
                }
            } else if (g_nm_ov == NM_OV_NONE &&
                       x864 >= NM_ROW_X && x864 <= 792 &&
                       y480 >= NM_ROW_Y0 && y480 < NM_ROW_Y0 + NM_PAGE_ROWS * NM_ROW_H) {
                int r = (y480 - NM_ROW_Y0) / NM_ROW_H;
                if (g_nm_depth == 0) {
                    if (r >= 0 && r < NM_NCATS) {
                        nm_enter_cat(r);
                    }
                } else {
                    nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
                    int page_base = (lv->sel / NM_PAGE_ROWS) * NM_PAGE_ROWS;
                    int idx = page_base + r;
                    if (idx >= 0 && idx < g_nm_nitems) {
                        lv->sel = (int16_t)idx;
                        g_nm_focus = NM_F_LIST;
                        nm_activate_item(g_nm_items[idx]);
                        g_need_redraw = 1u;
                    }
                }
            }
        }
        g_nm_tp_arm = 0u;
        g_nm_tp_drag = 0u;
        return;
    }

    if (st == 3) {
        if (g_nm_ov == NM_OV_INT && g_nm_drag_slider) {
            nm_set_int_from_x(x864);
            return;
        }
        if (g_nm_tp_arm) {
            int dy = y480 - (int)g_nm_tp_y0;
            if (!g_nm_tp_drag && (dy >= 26 || dy <= -26)) {
                g_nm_tp_drag = 1u;
            }
            if (g_nm_tp_drag) {
                if (g_nm_ov == NM_OV_CHOICE && g_nm_ov_n > 7) {
                    int delta_rows = -dy / 40;
                    int ns = nm_clamp((int)g_nm_tp_base + delta_rows, 0, g_nm_ov_n - 7);
                    if (ns != g_nm_ov_scroll) {
                        g_nm_ov_scroll = ns;
                        if (g_nm_ov_sel < ns) g_nm_ov_sel = ns;
                        else if (g_nm_ov_sel >= ns + 7) g_nm_ov_sel = ns + 6;
                        g_need_redraw = 1u;
                    }
                } else if (g_nm_ov == NM_OV_NONE && g_nm_depth > 0 && g_nm_nitems > NM_PAGE_ROWS) {
                    int delta_pages = -dy / 96;
                    if (delta_pages != 0) {
                        nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
                        int npages = (g_nm_nitems + NM_PAGE_ROWS - 1) / NM_PAGE_ROWS;
                        int base_p = (int)g_nm_tp_base / NM_PAGE_ROWS;
                        int np = nm_clamp(base_p + delta_pages, 0, npages - 1);
                        int nsel = nm_clamp(np * NM_PAGE_ROWS, 0, g_nm_nitems - 1);
                        if (lv->sel != nsel) {
                            lv->sel = (int16_t)nsel;
                            g_need_redraw = 1u;
                        }
                    }
                }
            }
        }
        return;
    }

    if (st != 1) return;

    g_nm_tp_arm = 0u;
    g_nm_tp_drag = 0u;

    if (g_nm_peek) {
        g_nm_peek = 0u;
        g_need_redraw = 1u;
        return;
    }

    /* Bottom-left [↩] button */
    if (x864 <= 98 && y480 >= 424) {
        nm_pop_level();
        return;
    }

    if (g_nm_ov == NM_OV_VERINFO) {
        return;
    }

    /* Active overlays */
    if (g_nm_ov == NM_OV_CHOICE) {
        int vis = (g_nm_ov_n < 7) ? g_nm_ov_n : 7;
        int rh = 52;
        int ph = vis * rh + 8;
        int px = 412, pw = 370;
        int py = (NM_H - ph) / 2;
        if (x864 >= px && x864 < px + pw && y480 >= py && y480 < py + ph) {
            if (g_nm_ov_n > 7 && x864 >= px + pw - 30) {
                /* Scrollbar tap steps choice window by 4 rows */
                int step = (y480 < py + ph / 2) ? -4 : 4;
                g_nm_ov_scroll = nm_clamp(g_nm_ov_scroll + step, 0, g_nm_ov_n - 7);
                if (g_nm_ov_sel < g_nm_ov_scroll) g_nm_ov_sel = g_nm_ov_scroll;
                else if (g_nm_ov_sel >= g_nm_ov_scroll + 7) g_nm_ov_sel = g_nm_ov_scroll + 6;
                g_need_redraw = 1u;
            } else if (y480 >= py + 4 && y480 < py + 4 + vis * rh) {
                int r = (y480 - (py + 4)) / rh;
                int idx = g_nm_ov_scroll + r;
                if (idx >= 0 && idx < g_nm_ov_n) {
                    g_nm_ov_sel = idx;
                    g_need_redraw = 1u;
                }
                g_nm_tp_x0 = (int16_t)x864;
                g_nm_tp_y0 = (int16_t)y480;
                g_nm_tp_base = (int16_t)g_nm_ov_scroll;
                g_nm_tp_arm = 1u;
            }
        } else {
            g_nm_ov = NM_OV_NONE;
            g_need_redraw = 1u;
        }
        return;
    }

    if (g_nm_ov == NM_OV_CONFIRM) {
        int px = 210, pw = 490, py = 152, ph = 186;
        if (x864 >= px + 16 && x864 < px + pw - 16 && y480 >= py + 70 && y480 < py + 174) {
            int r = (y480 - (py + 70)) / 52;
            if (r == 0) { /* 是 / Yes */
                item *it = g_nm_ov_it;
                g_nm_ov = NM_OV_NONE;
                if (it && it->changed) {
                    it->changed(it);
                    nm_mark_dirty();
                }
            } else {
                g_nm_ov = NM_OV_NONE;
            }
            g_need_redraw = 1u;
        } else if (x864 < px || x864 >= px + pw || y480 < py || y480 >= py + ph) {
            g_nm_ov = NM_OV_NONE;
            g_need_redraw = 1u;
        }
        return;
    }

    if (g_nm_ov == NM_OV_INT) {
        int px = 166, pw = 600, py = 162, ph = 164;
        if (x864 < px || x864 >= px + pw || y480 < py || y480 >= py + ph) {
            g_nm_ov = NM_OV_NONE; /* Tap outside confirms live value */
            g_need_redraw = 1u;
            return;
        }
        if (y480 >= py + 58 && y480 <= py + 126) {
            if (x864 >= 188 && x864 <= 262) {
                nm_step_int(-1);
            } else if (x864 >= 668 && x864 <= 744) {
                nm_step_int(1);
            } else if (x864 >= 264 && x864 <= 666) {
                g_nm_drag_slider = 1u;
                nm_set_int_from_x(x864);
            }
        } else if (y480 > py + 126 && x864 >= px + pw / 2 - 80 && x864 <= px + pw / 2 + 80) {
            g_nm_ov = NM_OV_NONE; /* Tap on 'SET 确定 / SET OK' confirms & closes popup */
            g_need_redraw = 1u;
        }
        return;
    }

    /* Tap on NOVA ✨ icon on left rail */
    if (x864 <= 122 && y480 >= NM_CUT_Y0 && y480 <= NM_CUT_Y1) {
        g_nm_depth = 0;
        g_nm_focus = NM_F_CAT;
        g_need_redraw = 1u;
        return;
    }

    /* Tap on stock tab slots when opened directly via Hold MENU (not over stock) -> close */
    if (!g_nm_over_stock && x864 <= 122 && y480 >= 33 && y480 < NM_CUT_Y0) {
        gx9_natmenu_close(0, 0u);
        return;
    }

    /* Tap on right scrollbar / page area -> step page */
    if (g_nm_focus == NM_F_LIST && g_nm_depth > 0 && g_nm_nitems > NM_PAGE_ROWS && x864 >= 795) {
        nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
        int npages = (g_nm_nitems + NM_PAGE_ROWS - 1) / NM_PAGE_ROWS;
        int cur_p = lv->sel / NM_PAGE_ROWS;
        int next_p = (y480 < 268) ? ((cur_p + npages - 1) % npages) : ((cur_p + 1) % npages);
        lv->sel = (int16_t)nm_clamp(next_p * NM_PAGE_ROWS, 0, g_nm_nitems - 1);
        g_need_redraw = 1u;
        return;
    }

    /* Press on one of the 8 right-list rows (x = 127..788, y = 8..471): highlight immediately, activate on release */
    if (x864 >= NM_ROW_X && x864 <= 792 && y480 >= NM_ROW_Y0 && y480 < NM_ROW_Y0 + NM_PAGE_ROWS * NM_ROW_H) {
        int r = (y480 - NM_ROW_Y0) / NM_ROW_H;
        if (g_nm_depth == 0) {
            if (r >= 0 && r < NM_NCATS) {
                g_nm_cat_sel = r;
                g_nm_focus = NM_F_CAT;
                g_need_redraw = 1u;
                g_nm_tp_x0 = (int16_t)x864;
                g_nm_tp_y0 = (int16_t)y480;
                g_nm_tp_base = 0;
                g_nm_tp_arm = 1u;
            }
        } else {
            nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
            int page_base = (lv->sel / NM_PAGE_ROWS) * NM_PAGE_ROWS;
            int idx = page_base + r;
            if (idx >= 0 && idx < g_nm_nitems) {
                lv->sel = (int16_t)idx;
                g_nm_focus = NM_F_LIST;
                g_need_redraw = 1u;
            }
            g_nm_tp_x0 = (int16_t)x864;
            g_nm_tp_y0 = (int16_t)y480;
            g_nm_tp_base = lv->sel;
            g_nm_tp_arm = 1u;
        }
    }
}

/* ---- Key / Dial Tick & Left-Rail Circular Handshake ---- */

static int nm_read_dials(uint32_t *key_status, int consume)
{
    if (!key_status) return 0;
    int16_t fd = *(volatile int16_t *)((uint8_t *)key_status + 0x32u);
    int16_t rd = *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu);
    if (fd == 0 && rd == 0) return 0;
    int step = (fd < 0 ? 1 : (fd > 0 ? -1 : 0)) +
               (rd < 0 ? 1 : (rd > 0 ? -1 : 0));
    if (consume) {
        *(volatile int16_t *)((uint8_t *)key_status + 0x2Eu) = 0;
        *(volatile int16_t *)((uint8_t *)key_status + 0x32u) = 0;
        *(volatile uint32_t *)0x05ECAC90u = 0u;
    }
    return step;
}

int gx9_natmenu_tick(uint32_t *key_status, uint32_t keys, uint32_t rising)
{
    /* Replay synthetic K_FN2 pulse to close underlying stock menu when exiting to Live View */
    if (g_nm_pulse_ticks > 0u) {
        if (g_nm_pulse_key != K_FN2 && !gx9_stock_menu_ram_open()) {
            g_nm_pulse_ticks = 0u;
        } else {
            if (key_status) *key_status |= g_nm_pulse_key;
            g_nm_pulse_ticks--;
        }
    }

    /* Swallow held close key until physically released */
    if (g_nm_swallow) {
        g_nm_swallow &= keys;
        if (key_status) *key_status &= ~g_nm_swallow;
    }

    if (g_nm_delegated || menu_is_open()) {
        return 0;
    }

    /* Deferred touch-open or zero-flash auto-open request from ISR / AVIO hook */
    if (g_nm_touch_open_req || g_nm_auto_open_req) {
        g_nm_touch_open_req = 0u;
        g_nm_auto_open_req = 0u;
        g_nm_stock_vis_prev = 1u;
        gx9_natmenu_open(1, NM_F_CAT);
    }

    if (!g_nm_open) {
        if (g_nm_closing_ticks > 0u) {
            g_nm_closing_ticks--;
            uint32_t stock_pa = gx9_natmenu_stock_osd_pa();
            if ((p_plain_shooting() && !gx9_stock_rail_visible_on_pa(stock_pa)) || g_nm_closing_ticks == 0u) {
                g_nm_closing_ticks = 0u;
                volatile nova_io_mbox_t *io_c = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
                io_c->nova_osd_pa = 0u;
                __asm__ volatile ("dsb sy" ::: "memory");
                gx9_natmenu_commit_plane6_hw(stock_pa);
            }
            return 0;
        }
        nm_idle_lv_save_tick(keys);
        if (!p_plain_shooting() && g_hud_active_slot != 0u) {
            volatile nova_io_mbox_t *io_h = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
            g_hud_active_slot = 0u;
            g_last_hud_hash = 0u;
            io_h->nova_hud_pa = 0u;
            io_h->nova_hud_seq = ++g_hud_seq;
        }
        uint32_t osd_pa = gx9_natmenu_stock_osd_pa();
        int rail_vis = gx9_stock_rail_visible_on_pa(osd_pa);
        if (rail_vis) {
            /* Panasonic native menu memory: if user was last on NOVA ✨ tab when menu closed,
             * automatically resume NOVA at the exact saved category/row when MENU opens! */
            if (!g_nm_stock_vis_prev && g_nm_last_on_nova && g_nm_pulse_ticks == 0u) {
                g_nm_stock_vis_prev = 1u;
                gx9_natmenu_open(1, NM_F_CAT);
                return 1;
            }
            g_nm_stock_vis_prev = 1u;
            gx9_natmenu_stamp_stock_osd(osd_pa);

            /* Intercept UP/DOWN on the stock Left Root Rail to step onto NOVA ✨ */
            if (gx9_stock_menu_on_rail() && g_nm_pulse_ticks == 0u && g_nm_swallow == 0u) {
                uint8_t tab = *(volatile uint8_t *)GX9_STMENU_TAB_PA;
                int play_en = gx9_stock_play_tab_enabled(osd_pa);
                int is_bottom = (tab == 3u) || (!play_en && tab == 21u);
                int is_top    = (tab == 0u);
                int dstep     = nm_read_dials(key_status, 0);

                if (is_bottom && ((rising & K_DOWN) || dstep > 0)) {
                    if (dstep != 0) nm_read_dials(key_status, 1);
                    if (key_status) *key_status &= ~K_DOWN;
                    gx9_natmenu_open(1, NM_F_RAIL);
                    return 1;
                }
                if (is_top && ((rising & K_UP) || dstep < 0)) {
                    if (dstep != 0) nm_read_dials(key_status, 1);
                    if (key_status) *key_status &= ~K_UP;
                    gx9_natmenu_open(1, NM_F_RAIL);
                    return 1;
                }
            }
        } else {
            if (!gx9_stock_menu_ram_open()) {
                g_nm_stock_vis_prev = 0u;
            }
            gx9_natmenu_unstamp_stock_osd();
        }
        return 0;
    }

    g_nm_stock_vis_prev = g_nm_over_stock ? 1u : 0u;

    /* ---- natmenu IS OPEN ---- */

    /* Half-press shutter / Full shutter / Movie Rec / Playback: close immediately and pass through! */
    if (keys & (K_HALF | 0x02u | K_MOVIE | K_PLAY)) {
        /* Preserve last_on_nova = 1 on shutter/movie exit, without pulsing K_FN2 or writing SD mid-shot */
        nm_snapshot_cursor();
        g_nm_last_on_nova = 1u;
        g_nm_pos_dirty = 1u;
        g_nm_open = 0u;
        g_nm_over_stock = 0u;
        g_nm_peek = 0u;
        g_nm_ov = NM_OV_NONE;
        g_nm_depth = 0;
        g_nm_rail_pre_ticks = 0u;
        g_nm_rail_pre_tries = 0u;
        g_nm_handoff_active = 0u;
        g_nm_handoff_phase  = 0u;
        g_nm_handoff_key    = 0u;
        volatile nova_io_mbox_t *io_s = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
        io_s->nova_osd_pa = 0u;
        gx9_natmenu_commit_plane6_hw(gx9_natmenu_stock_osd_pa());
        return 0;
    }

    /* If opened over stock menu and stock menu somehow closed underneath (e.g. power-save), close too */
    if (g_nm_over_stock && !gx9_stock_menu_ram_open()) {
        gx9_natmenu_close(1, 0u);
        return 0;
    }

    /* Drain queued touch events */
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (g_gx9_touch_hooked) {
        io->nova_owns_touch = 0u;
        while (g_tp_tail != g_tp_head) {
            uint32_t ev = g_tp_q[g_tp_tail];
            __asm__ volatile ("dmb ish" ::: "memory");
            g_tp_tail = (uint8_t)((g_tp_tail + 1u) & 63u);
            int st = (int)((ev >> 24) & 3u);
            int nx = (int)((ev >> 12) & 0xfffu);
            int ny = (int)(ev & 0xfffu);
            gx9_natmenu_touch(nx, ny, st);
        }
    } else if (io->magic == NOVA_IO_MAGIC) {
        io->nova_owns_touch = 1u;
        if (io->tp_seq != g_last_tp_seq) {
            g_last_tp_seq = io->tp_seq;
            uint8_t down = io->tp_down;
            int st = 0;
            if (down && !g_tp_was_down) st = 1;
            else if (!down && g_tp_was_down) st = 2;
            else if (down && g_tp_was_down) st = 3;
            g_tp_was_down = down;
            if (st != 0) {
                gx9_natmenu_touch(nm_clamp((int)io->tp_x, 0, NM_W - 1),
                                  nm_clamp((int)io->tp_y, 0, NM_H - 1), st);
            }
        }
    }

    if (!g_nm_open || g_nm_delegated) return 1;

    int dstep = nm_read_dials(key_status, 1);

    /* Non-blocking stock-rail alignment handoff: keeps NOVA steady on Plane 6 while pulsing
     * K_LEFT (to exit 2nd/3rd-level right list) and shortest-path K_UP/K_DOWN until underlying
     * stock lands on (Left Root Rail INLIST==0, STATE==27, target_tab), then flips atomically! */
    if (g_nm_handoff_active) {
        if (rising & K_FN2) {
            g_nm_handoff_active = 0u;
            gx9_natmenu_close(0, K_FN2);
            return 1;
        }
        if (rising & (K_RIGHT | K_MENU)) {
            g_nm_handoff_active = 0u;
            g_nm_handoff_phase = 0u;
            g_nm_handoff_key = 0u;
            g_nm_focus = NM_F_CAT;
            g_need_redraw = 1u;
        } else {
            int play_en = gx9_stock_play_tab_enabled(gx9_natmenu_stock_osd_pa());
            uint32_t synth_key = 0u;

            if (g_nm_handoff_phase > 0u) {
                /* phase 5,4,3 = hold synthetic key (30ms); phase 2,1 = guaranteed 0u release gap (20ms) */
                if (g_nm_handoff_phase >= 3u) {
                    synth_key = g_nm_handoff_key;
                }
                g_nm_handoff_phase--;
            } else {
                uint32_t need = nm_stock_next_step_key(g_nm_handoff_target, play_en);
                if (need == 0u || g_nm_handoff_budget == 0u) {
                    g_nm_handoff_active = 0u;
                    gx9_natmenu_close(1, g_nm_swallow);
                    return 1;
                }
                g_nm_handoff_key = need;
                g_nm_handoff_phase = 4u; /* current tick + 2 more ticks = 30ms press, then 20ms release */
                synth_key = need;
            }

            if (g_nm_handoff_budget > 0u) {
                g_nm_handoff_budget--;
            }
            *(volatile uint32_t *)0x05ECAC90u = 0u;
            if (key_status) {
                *key_status &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT |
                                 K_MENU | K_FN2 | K_DISP | GX9_KEY_FN);
                *key_status |= synth_key;
            }
            return 1;
        }
    }

    /* Left Rail Focus (NM_F_RAIL): UP/DOWN hands cleanly back to stock bottom tab (▶/👤⭐) or top tab (📷)! */
    if (g_nm_focus == NM_F_RAIL && g_nm_ov == NM_OV_NONE) {
        if ((rising & K_UP) || dstep < 0 || (rising & K_DOWN) || dstep > 0) {
            int go_up = ((rising & K_UP) || dstep < 0) ? 1 : 0;
            uint32_t phys_dir = go_up ? K_UP : K_DOWN;
            uint32_t sw = (keys & phys_dir);
            if (!g_nm_over_stock) {
                gx9_natmenu_close(0, sw);
                return 1;
            }
            int play_en = gx9_stock_play_tab_enabled(gx9_natmenu_stock_osd_pa());
            uint8_t target_tab = go_up ? (play_en ? 3u : 21u) : 0u;

            /* Fast 0-ms path when underlying stock is already on the Left Root Rail at target_tab
             * and no background K_LEFT pulse is mid-press */
            if (g_nm_rail_pre_ticks < 3u && nm_stock_next_step_key(target_tab, play_en) == 0u) {
                if (key_status) *key_status &= ~phys_dir;
                *(volatile uint32_t *)0x05ECAC90u = 0u;
                gx9_natmenu_close(1, sw);
                return 1;
            }

            /* Otherwise hold NOVA frame cleanly and drive underlying stock to (Rail, target_tab) */
            int was_pre_held = (g_nm_rail_pre_ticks >= 3u);
            g_nm_swallow |= sw;
            g_nm_rail_pre_ticks = 0u;
            g_nm_handoff_target = target_tab;
            g_nm_handoff_budget = 64u;
            g_nm_handoff_key    = nm_stock_next_step_key(target_tab, play_en);
            g_nm_handoff_phase  = was_pre_held ? 2u : 5u;
            g_nm_handoff_active = 1u;
            *(volatile uint32_t *)0x05ECAC90u = 0u;
            if (key_status) {
                *key_status &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT |
                                 K_MENU | K_FN2 | K_DISP | GX9_KEY_FN);
                if (g_nm_handoff_phase == 5u) {
                    *key_status |= g_nm_handoff_key;
                    g_nm_handoff_phase = 4u;
                }
            }
            return 1;
        }
        if (rising & (K_RIGHT | K_MENU)) {
            g_nm_rail_pre_ticks = 0u;
            g_nm_rail_pre_tries = 0u;
            g_nm_focus = NM_F_CAT;
            g_need_redraw = 1u;
        } else if (rising & K_FN2) {
            gx9_natmenu_close(0, K_FN2);
            return 1;
        }

        /* Proactive background pre-exit: while user rests on NOVA's Left Rail (NM_F_RAIL),
         * silently pulse K_LEFT to exit underlying stock's 2nd/3rd-level right list back to
         * stock Left Root Rail (INLIST==0, STATE==27) so subsequent UP/DOWN is near-instant! */
        uint32_t bg_left = 0u;
        if (g_nm_over_stock && g_nm_focus == NM_F_RAIL && !(keys & K_LEFT)) {
            if (gx9_stock_menu_on_rail()) {
                g_nm_rail_pre_ticks = 0u;
                g_nm_rail_pre_tries = 0u;
            } else if (gx9_stock_menu_ram_open()) {
                if (g_nm_rail_pre_ticks > 0u) {
                    if (g_nm_rail_pre_ticks >= 3u) bg_left = K_LEFT;
                    g_nm_rail_pre_ticks--;
                } else if (g_nm_rail_pre_tries < 4u) {
                    g_nm_rail_pre_tries++;
                    g_nm_rail_pre_ticks = 5u; /* ticks 5,4,3 = press K_LEFT; ticks 2,1 = release */
                    bg_left = K_LEFT;
                    g_nm_rail_pre_ticks--;
                }
            }
        }

        *(volatile uint32_t *)0x05ECAC90u = 0u;
        if (key_status) {
            *key_status &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT |
                             K_MENU | K_FN2 | K_DISP | GX9_KEY_FN);
            *key_status |= bg_left;
        }
        return 1;
    }

    /* Note: K_DISP peek disabled in native stock-menu fusion mode (Live View tuning uses Quick Floating Card) */

    /* Hold-to-repeat for UP / DOWN (or LEFT / RIGHT inside NM_OV_INT slider) */
    int8_t hold_dir = 0;
    if (g_nm_ov == NM_OV_INT) {
        if (keys & (K_LEFT | K_DOWN)) hold_dir = -1;
        else if (keys & (K_RIGHT | K_UP)) hold_dir = 1;
    } else {
        if (keys & K_UP) hold_dir = -1;
        else if (keys & K_DOWN) hold_dir = 1;
    }
    if (hold_dir != 0) {
        if (hold_dir != g_nm_rep_dir) {
            g_nm_rep_dir = hold_dir;
            g_nm_rep_cnt = 0u;
            if (g_nm_ov == NM_OV_INT) nm_step_int(hold_dir);
            else nm_move_vertical(hold_dir);
        } else {
            g_nm_rep_cnt++;
            if (g_nm_rep_cnt >= 26u && ((g_nm_rep_cnt - 26u) % 4u) == 0u) {
                if (g_nm_ov == NM_OV_INT) nm_step_int(hold_dir);
                else nm_move_vertical(hold_dir);
            }
        }
    } else {
        g_nm_rep_dir = 0;
        g_nm_rep_cnt = 0u;
    }

    if (dstep != 0) {
        if (g_nm_ov == NM_OV_INT) nm_step_int(dstep);
        else nm_move_vertical(dstep > 0 ? 1 : -1);
    }

    /* LEFT / RIGHT / SET (K_MENU) / Back (K_FN2) */
    if (g_nm_ov == NM_OV_CHOICE) {
        if (rising & K_MENU) {
            nm_commit_choice(g_nm_ov_sel);
        } else if (rising & (K_FN2 | K_LEFT)) {
            g_nm_ov = NM_OV_NONE;
            g_need_redraw = 1u;
        }
    } else if (g_nm_ov == NM_OV_CONFIRM) {
        if (rising & (K_LEFT | K_RIGHT)) {
            g_nm_ov_sel ^= 1;
            g_need_redraw = 1u;
        } else if (rising & K_MENU) {
            item *it = g_nm_ov_it;
            int yes = (g_nm_ov_sel == 0);
            g_nm_ov = NM_OV_NONE;
            if (yes && it && it->changed) {
                it->changed(it);
                nm_mark_dirty();
            }
            g_need_redraw = 1u;
        } else if (rising & K_FN2) {
            g_nm_ov = NM_OV_NONE;
            g_need_redraw = 1u;
        }
    } else if (g_nm_ov == NM_OV_VERINFO) {
        if (rising & (K_FN2 | K_LEFT | K_MENU)) {
            g_nm_ov = NM_OV_NONE;
            g_need_redraw = 1u;
        }
    } else if (g_nm_ov == NM_OV_INT) {
        if (rising & K_MENU) {
            g_nm_ov = NM_OV_NONE;
            g_nm_peek = 0u;
            g_need_redraw = 1u;
        } else if (rising & K_FN2) {
            nm_pop_level();
        }
    } else if (g_nm_focus == NM_F_CAT) {
        if (rising & (K_MENU | K_RIGHT)) {
            nm_enter_cat(g_nm_cat_sel);
        } else if (rising & K_LEFT) {
            if (g_nm_over_stock) {
                g_nm_focus = NM_F_RAIL;
                g_nm_rail_pre_ticks = 0u;
                g_nm_rail_pre_tries = 0u;
                g_need_redraw = 1u;
            }
        } else if (rising & K_FN2) {
            gx9_natmenu_close(0, K_FN2);
            return 1;
        }
    } else if (g_nm_focus == NM_F_LIST) {
        nm_level_t *lv = (g_nm_depth > 0) ? &g_nm_stk[g_nm_depth - 1] : 0;
        item *cur_it = (lv && g_nm_nitems > 0) ? g_nm_items[nm_clamp(lv->sel, 0, g_nm_nitems - 1)] : 0;
        if (rising & K_MENU) {
            nm_activate_item(cur_it);
        } else if (rising & K_RIGHT) {
            if (cur_it && (cur_it->type == IT_SUB || cur_it->type == IT_TOGGLE ||
                           cur_it->type == IT_CHOICE || cur_it->type == IT_INT)) {
                nm_activate_item(cur_it);
            }
        } else if (rising & (K_LEFT | K_FN2)) {
            nm_pop_level();
        }
    }

    if (g_nm_toast_until != 0u && g_now_ms >= g_nm_toast_until) {
        g_nm_toast_until = 0u;
        g_nm_toast[0] = '\0';
        g_need_redraw = 1u;
    }

    if (key_status) {
        *key_status &= ~(K_UP | K_DOWN | K_LEFT | K_RIGHT |
                         K_MENU | K_FN2 | K_DISP | GX9_KEY_FN);
    }
    *(volatile uint32_t *)0x05ECAC90u = 0u;
    return 1;
}

/* ---- Single-Pass 1:1 864x480 Direct 0xRRGGBBAA Native GX9 Renderer (<1.5ms/frame!) ---- */

static u32 *g_nm_fb_cur = 0;

/* Fast SIMD-in-GPR 0xRRGGBBAA blend of opaque fg over opaque bg with 0..255 coverage */
static inline u32 nm_osd_mix(u32 bg, u32 fg, u32 cov255)
{
    if (cov255 >= 254u) return fg;
    if (cov255 == 0u) return bg;
    u32 a = cov255 + (cov255 >> 7); /* 0..256 */
    u32 ia = 256u - a;
    u32 rb = ((((fg >> 8) & 0x00ff00ffu) * a + ((bg >> 8) & 0x00ff00ffu) * ia) & 0xff00ff00u);
    u32 gg = ((((fg >> 16) & 0xffu) * a + ((bg >> 16) & 0xffu) * ia) << 8) & 0x00ff0000u;
    return rb | gg | 0xffu;
}

static void nm_osd_fill(int x, int y, int w, int h, u32 col)
{
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > NM_W) ? NM_W : (x + w);
    int y1 = (y + h > NM_H) ? NM_H : (y + h);
    if (x1 <= x0 || y1 <= y0) return;
    int cnt = x1 - x0;
    for (int yy = y0; yy < y1; yy++) {
        u32 *p = g_nm_fb_cur + (uint32_t)yy * GX9_OSD_STRIDE + x0;
        int n = cnt;
        while (n >= 4) {
            p[0] = col; p[1] = col; p[2] = col; p[3] = col;
            p += 4; n -= 4;
        }
        while (n-- > 0) *p++ = col;
    }
}

static void nm_osd_rrect(int x, int y, int w, int h, int r, u32 col)
{
    if (w <= 0 || h <= 0) return;
    if (r <= 1) { nm_osd_fill(x, y, w, h, col); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int rr = r * 4;
    int rr2 = rr * rr;
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= NM_H) continue;
        int dy = (j < r) ? (r - 1 - j) : ((j >= h - r) ? (j - (h - r)) : -1);
        if (dy < 0) {
            nm_osd_fill(x, yy, w, 1, col);
        } else {
            u32 *row = g_nm_fb_cur + (uint32_t)yy * GX9_OSD_STRIDE;
            int xl = x + r, xr = x + w - r;
            if (xr > xl) nm_osd_fill(xl, yy, xr - xl, 1, col);
            for (int dx = 0; dx < r; dx++) {
                int px = r - 1 - dx;
                int hit = 0;
                for (int sy = 0; sy < 2; sy++) {
                    int Y = dy * 4 + sy * 2 + 1;
                    for (int sx = 0; sx < 2; sx++) {
                        int X = px * 4 + sx * 2 + 1;
                        if (X * X + Y * Y <= rr2) hit++;
                    }
                }
                if (hit > 0) {
                    u32 cov = (u32)hit * 64u - 1u;
                    int xA = x + dx, xB = x + w - 1 - dx;
                    if (xA >= 0 && xA < NM_W) row[xA] = (hit == 4) ? col : nm_osd_mix(row[xA], col, cov);
                    if (xB >= 0 && xB < NM_W && xB != xA) row[xB] = (hit == 4) ? col : nm_osd_mix(row[xB], col, cov);
                }
            }
        }
    }
}

static void nm_osd_rframe(int x, int y, int w, int h, int t, u32 col)
{
    nm_osd_fill(x + 1, y, w - 2, t, col);
    nm_osd_fill(x + 1, y + h - t, w - 2, t, col);
    nm_osd_fill(x, y + 1, t, h - 2, col);
    nm_osd_fill(x + w - t, y + 1, t, h - 2, col);
}

/* 1:1 Panasonic GX9 Stock Submenu Leading Triangle ▶ (measured from stock MyMenu "▶我的菜单设置":
 * x = 150..184 (35px wide), y = ry+12..ry+44 (33px tall, centered at ry+28), 4x subpixel anti-aliased) */
static void nm_osd_tri_right(int x0, int cy, int w, int half_h, u32 col, u32 bg)
{
    for (int dy = -half_h; dy <= half_h; dy++) {
        int yy = cy + dy;
        if (yy < 0 || yy >= NM_H) continue;
        u32 *row = g_nm_fb_cur + (uint32_t)yy * GX9_OSD_STRIDE;
        /* Subpixel 4-sample vertical supersampling for razor-sharp diagonal edges */
        for (int dx = 0; dx < w; dx++) {
            int xx = x0 + dx;
            if (xx < 0 || xx >= NM_W) continue;
            int hit = 0;
            for (int sy = 0; sy < 4; sy++) {
                int y4 = dy * 4 + (sy * 2 - 3); /* 4 sub-rows in [-4*half_h-3 .. +4*half_h+3] */
                int ay4 = (y4 < 0) ? -y4 : y4;
                /* Triangle edge: ay4 <= (4*half_h + 2) * (w - 1 - dx) / (w - 1) */
                if (ay4 * (w - 1) <= (4 * half_h + 2) * (w - 1 - dx)) {
                    hit++;
                }
            }
            if (hit == 4) {
                row[xx] = col;
            } else if (hit > 0) {
                row[xx] = nm_osd_mix(bg, col, (u32)hit * 64u - 1u);
            }
        }
    }
}

static unsigned nm_next_utf8(const char **ps)
{
    const uint8_t *p = (const uint8_t *)*ps;
    unsigned c = *p++;
    if (c >= 0xf0u) {
        c = ((c & 7u) << 18) | ((p[0] & 63u) << 12) | ((p[1] & 63u) << 6) | (p[2] & 63u);
        p += 3;
    } else if (c >= 0xe0u) {
        c = ((c & 15u) << 12) | ((p[0] & 63u) << 6) | (p[1] & 63u);
        p += 2;
    } else if (c >= 0xc0u) {
        c = ((c & 31u) << 6) | (p[0] & 63u);
        p += 1;
    }
    *ps = (const char *)p;
    return c;
}

static int nm_find_glyph_idx(unsigned cp)
{
    if (cp < 128u) {
        return (int)g_nm_ascii_idx[cp];
    }
    int lo = 0, hi = NM_FONT_NGLYPHS - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        unsigned mcp = g_nm_font_tab[mid].cp;
        if (mcp == cp) return mid;
        if (mcp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

static void nm_decode_font_glyph(const nm_glyph_t *g, uint8_t *dst)
{
    int total = (int)g->w * (int)g->h;
    const uint8_t *p = g_nm_font_blob + g->off;
    int k = 0;
    while (k < total) {
        uint8_t b = *p++;
        if (b & 0x80u) {
            int r = (int)(b & 0x7fu) + 1;
            while (r-- > 0 && k < total) dst[k++] = 0u;
        } else {
            int r = (int)(b >> 4) + 1;
            uint8_t v = (uint8_t)(b & 0x0fu);
            while (r-- > 0 && k < total) dst[k++] = v;
        }
    }
}

/* 128-slot direct-mapped decoded glyph cache in High DDR (0x0AC00000..0x0AC7E1FF, 504.5 KB):
 * 100% outside Core-3 Linux (0x00120000..0x03DFFFFF) and isolated from HUD_CACHED_0/1 & NOVA_FB0/1! */
typedef struct {
    uint32_t tag;
    uint8_t  pix[72 * 56];
} nm_gcache_slot_t;

#define NM_GCACHE_SLOTS 128u
#define NM_GCACHE_BASE  ((nm_gcache_slot_t *)0x0AC00000u)

static void nm_prepare_gcache(void)
{
    if (!g_nm_gcache_dirty) return;
    g_nm_gcache_gen++;
    if (g_nm_gcache_gen >= 0x7ffffu) g_nm_gcache_gen = 1u;
    nm_gcache_slot_t *slots = NM_GCACHE_BASE;
    for (uint32_t i = 0; i < NM_GCACHE_SLOTS; i++) {
        slots[i].tag = 0u;
    }
    g_nm_gcache_dirty = 0u;
}

static const uint8_t *nm_get_decoded_glyph(int gidx, const nm_glyph_t *g)
{
    uint32_t want_tag = (g_nm_gcache_gen << 12) | ((uint32_t)gidx & 0xfffu);
    nm_gcache_slot_t *slot = &NM_GCACHE_BASE[(uint32_t)gidx & (NM_GCACHE_SLOTS - 1u)];
    if (slot->tag != want_tag) {
        nm_decode_font_glyph(g, slot->pix);
        slot->tag = want_tag;
    }
    return slot->pix;
}

/* Render or measure UTF-8 string using official GX9 W3 font directly in 0xRRGGBBAA;
 * bg_hint != 0 enables 16-entry palette single-load pixel blitting (0 multiplies per pixel!). */
static int nm_text_ex(int x, int y_top, const char *s, u32 col, u32 bg_hint, int sx256, int draw)
{
    if (!s || !*s) return 0;
    if (draw && (y_top >= NM_H || y_top + 48 <= 0)) draw = 0;

    u32 pal[16];
    int use_pal = (draw && sx256 == 256 && bg_hint != 0u);
    if (use_pal) {
        pal[0] = bg_hint;
        for (u32 v = 1u; v < 15u; v++) {
            pal[v] = nm_osd_mix(bg_hint, col, v * 17u);
        }
        pal[15] = col;
    }

    int pen256 = x * 256;
    while (*s) {
        unsigned cp = nm_next_utf8(&s);
        int gidx = nm_find_glyph_idx(cp);
        if (gidx < 0) gidx = nm_find_glyph_idx((unsigned)'?');
        if (gidx < 0) continue;
        const nm_glyph_t *g = &g_nm_font_tab[gidx];

        if (draw && g->w > 0 && g->h > 0 && (int)g->w <= 72 && (int)g->h <= 56) {
            int gx = (pen256 + (int)g->bx * sx256 + 128) >> 8;
            int gy = y_top + (int)g->by;
            int ow = (sx256 == 256) ? (int)g->w : (((int)g->w * sx256 + 200) >> 8);
            int oh = (int)g->h;
            if (ow > 0 && gy < NM_H && gy + oh > 0 && gx < NM_W && gx + ow > 0) {
                const uint8_t *gbuf = nm_get_decoded_glyph(gidx, g);
                int dy0 = (gy < 0) ? -gy : 0;
                int dy1 = (gy + oh > NM_H) ? (NM_H - gy) : oh;
                int dx0 = (gx < 0) ? -gx : 0;
                int dx1 = (gx + ow > NM_W) ? (NM_W - gx) : ow;

                if (sx256 == 256) {
                    if (use_pal) {
                        for (int dy = dy0; dy < dy1; dy++) {
                            u32 *drow = g_nm_fb_cur + (uint32_t)(gy + dy) * GX9_OSD_STRIDE + gx;
                            const uint8_t *srow = gbuf + dy * (int)g->w;
                            for (int dx = dx0; dx < dx1; dx++) {
                                uint8_t v = srow[dx];
                                if (v) drow[dx] = pal[v];
                            }
                        }
                    } else {
                        for (int dy = dy0; dy < dy1; dy++) {
                            u32 *drow = g_nm_fb_cur + (uint32_t)(gy + dy) * GX9_OSD_STRIDE + gx;
                            const uint8_t *srow = gbuf + dy * (int)g->w;
                            for (int dx = dx0; dx < dx1; dx++) {
                                uint8_t v = srow[dx];
                                if (!v) continue;
                                drow[dx] = (v == 15u) ? col : nm_osd_mix(drow[dx], col, (u32)v * 17u);
                            }
                        }
                    }
                } else {
                    for (int dy = dy0; dy < dy1; dy++) {
                        u32 *drow = g_nm_fb_cur + (uint32_t)(gy + dy) * GX9_OSD_STRIDE + gx;
                        const uint8_t *srow = gbuf + dy * (int)g->w;
                        for (int dx = dx0; dx < dx1; dx++) {
                            int sx0 = (dx * (int)g->w) / ow;
                            int sx1 = ((dx + 1) * (int)g->w + ow - 1) / ow;
                            if (sx1 <= sx0) sx1 = sx0 + 1;
                            if (sx1 > (int)g->w) sx1 = (int)g->w;
                            int sum = 0;
                            for (int k = sx0; k < sx1; k++) sum += srow[k];
                            u32 cov = (u32)((sum * 17) / (sx1 - sx0));
                            if (!cov) continue;
                            u32 base = bg_hint ? bg_hint : drow[dx];
                            drow[dx] = (cov >= 250u) ? col : nm_osd_mix(base, col, cov);
                        }
                    }
                }
            }
        }
        pen256 += (int)g->adv * sx256;
    }
    return (pen256 - x * 256 + 128) >> 8;
}

static inline int nm_text_w(const char *s)
{
    return nm_text_ex(0, 0, s, 0u, 0u, 256, 0);
}

static void nm_text_c_bg(int xc, int y_top, const char *s, u32 col, u32 bg)
{
    int w = nm_text_w(s);
    nm_text_ex(xc - w / 2, y_top, s, col, bg, 256, 1);
}

static void nm_text_fit_bg(int x, int y_top, const char *s, u32 col, u32 bg, int maxw)
{
    int w = nm_text_w(s);
    if (w <= maxw || w <= 0) {
        nm_text_ex(x, y_top, s, col, bg, 256, 1);
        return;
    }
    int sx = (maxw * 256) / w;
    if (sx < 140) sx = 140;
    nm_text_ex(x, y_top, s, col, bg, sx, 1);
}

static void nm_text_cfit_bg(int xc, int y_top, const char *s, u32 col, u32 bg, int maxw)
{
    int w = nm_text_w(s);
    int sx = 256;
    if (w > maxw && w > 0) {
        sx = (maxw * 256) / w;
        if (sx < 140) sx = 140;
        w = nm_text_ex(0, 0, s, 0u, 0u, sx, 0);
    }
    nm_text_ex(xc - w / 2, y_top, s, col, bg, sx, 1);
}

static void nm_text_rfit_bg(int xr, int y_top, const char *s, u32 col, u32 bg, int maxw)
{
    int w = nm_text_w(s);
    int sx = 256;
    if (w > maxw && w > 0) {
        sx = (maxw * 256) / w;
        if (sx < 140) sx = 140;
        w = nm_text_ex(0, 0, s, 0u, 0u, sx, 0);
    }
    nm_text_ex(xr - w, y_top, s, col, bg, sx, 1);
}

/* Blit pre-baked 8-bit icon centered at (cx, cy) onto flat bg in 0xRRGGBBAA (0 divisions, 0 RLE!) */
static void nm_blit_baked_icon(const nm_baked_ic_t *ic, int cx, int cy, u32 col, u32 bg)
{
    if (!ic || ic->w == 0u || ic->h == 0u) return;
    int ow = (int)ic->w, oh = (int)ic->h;
    int ox = cx - ow / 2;
    int oy = cy - oh / 2;
    for (int dy = 0; dy < oh; dy++) {
        int yy = oy + dy;
        if (yy < 0 || yy >= NM_H) continue;
        u32 *drow = g_nm_fb_cur + (uint32_t)yy * GX9_OSD_STRIDE;
        const uint8_t *srow = ic->cov + dy * ow;
        for (int dx = 0; dx < ow; dx++) {
            int xx = ox + dx;
            if (xx < 0 || xx >= NM_W) continue;
            uint8_t cov = srow[dx];
            if (!cov) continue;
            u32 base = bg ? bg : drow[xx];
            drow[xx] = (cov >= 250u) ? col : nm_osd_mix(base, col, cov);
        }
    }
}

/* Zero-division RLE decode of genuine GX9 stock inactive left rail (104x480) directly in 0xRRGGBBAA */
static void nm_blit_stock_left_rail_osd(u32 *fb_osd)
{
    int x = 0, y = 0;
    u32 *row = fb_osd;
    for (unsigned i = 0; i < sizeof(g_gx9_stock_rail_rle) && y < NM_H; i++) {
        uint8_t b = g_gx9_stock_rail_rle[i];
        if (b & 0x80u) {
            int skip = (int)(b & 0x7fu) + 1;
            x += skip;
            while (x >= 104 && y < NM_H) {
                x -= 104;
                y++;
                row += GX9_OSD_STRIDE;
            }
        } else {
            int run = (int)(b >> 4) + 1;
            uint32_t g = (uint32_t)(b & 0x0fu) * 17u;
            uint32_t pix = (g << 24) | (g << 16) | (g << 8) | 0xffu;
            while (run-- > 0 && y < NM_H) {
                row[x++] = pix;
                if (x == 104) {
                    x = 0;
                    y++;
                    row += GX9_OSD_STRIDE;
                }
            }
        }
    }
}

static void nm_draw_scrollbar_osd(int npages, int cur_page)
{
    if (npages < 2) return;

    char pbuf[16], t[8];
    pbuf[0] = '\0';
    fmt_int(t, cur_page + 1);
    s_cat(pbuf, t);
    s_cat(pbuf, "/");
    fmt_int(t, npages);
    s_cat(pbuf, t);
    nm_text_cfit_bg(825, 14, pbuf, NM_O_PAGE, NM_O_BG, 58);

    const int sx = 811, sy = 66, sw = 29, sh = 404;
    nm_osd_rrect(sx, sy, sw, sh, 12, NM_O_SB_BORDER);
    nm_osd_rrect(sx + 2, sy + 2, sw - 4, sh - 4, 10, NM_O_BG);

    const int tx = 821, tw = 9;
    const int ty0 = sy + 12, th_tot = sh - 24;
    for (int p = 0; p < npages; p++) {
        int seg_y0 = ty0 + (p * th_tot) / npages;
        int seg_y1 = ty0 + ((p + 1) * th_tot) / npages - (p + 1 < npages ? 3 : 0);
        int seg_h  = seg_y1 - seg_y0;
        if (seg_h < 6) seg_h = 6;
        nm_osd_fill(tx, seg_y0, tw, seg_h, (p == cur_page) ? NM_O_SB_THUMB : NM_O_SB_TRACK);
    }
}

static void nm_draw_overlays_osd(void)
{
    int en = (i18n_lang() == 1);
    if (g_nm_ov == NM_OV_CHOICE && g_nm_ov_it) {
        int vis = (g_nm_ov_n < 7) ? g_nm_ov_n : 7;
        int rh = 52;
        int ph = vis * rh + 8;
        int px = 412, pw = 370;
        int py = (NM_H - ph) / 2;

        nm_osd_fill(px - 2, py - 2, pw + 4, ph + 4, NM_O_POP_FRM);
        nm_osd_fill(px, py, pw, ph, NM_O_BG);

        for (int r = 0; r < vis; r++) {
            int idx = g_nm_ov_scroll + r;
            int ry = py + 4 + r * rh;
            int sel = (idx == g_nm_ov_sel);
            u32 bg = sel ? NM_O_AMBER : ((r & 1) ? NM_O_POP_BG1 : NM_O_POP_BG0);
            u32 fg = sel ? NM_O_INK : NM_O_TEXT;
            nm_osd_fill(px + 3, ry, pw - 6 - (g_nm_ov_n > 7 ? 12 : 0), rh, bg);

            const char *opt = "";
            if (g_nm_ov_is_tog) {
                opt = (idx == 0) ? "ON" : "OFF";
            } else if (g_nm_ov_is_fvar) {
                opt = (idx == 0) ? tr("Canonical") : feat_film_var_name(cfg.look, idx);
                if (!opt) opt = "";
            } else if (idx >= 0 && idx < g_nm_ov_it->nch && g_nm_ov_it->choices[idx]) {
                const char *raw = g_nm_ov_it->choices[idx];
                opt = tr(raw);
                if (strcmp(raw, "Off") == 0 || strcmp(raw, "OFF") == 0 || strcmp(raw, "关闭") == 0) opt = "OFF";
                else if (strcmp(raw, "On") == 0 || strcmp(raw, "ON") == 0) opt = "ON";
                else if (strcmp(raw, "AUTO (200)") == 0 || strcmp(raw, "AUTO (3200)") == 0) opt = "AUTO";
                else if (!en && strcmp(raw, "Black") == 0) opt = "全黑";
                else if (!en && strcmp(raw, "90% (action)") == 0) opt = "90%";
                else if (!en && strcmp(raw, "80% (title)") == 0) opt = "80%";
            }
            nm_text_fit_bg(px + 24, ry + 9, opt, fg, bg, pw - 48);
        }
        if (g_nm_ov_n > 7) {
            int sbx = px + pw - 11, sby = py + 8, sbh = ph - 16;
            nm_osd_fill(sbx, sby, 5, sbh, NM_O_SB_TRACK);
            int th = nm_clamp((sbh * 7) / g_nm_ov_n, 16, sbh);
            int ty = sby + ((sbh - th) * g_nm_ov_scroll) / (g_nm_ov_n - 7);
            nm_osd_fill(sbx, ty, 5, th, NM_O_SB_THUMB);
        }
    } else if (g_nm_ov == NM_OV_INT && g_nm_ov_it) {
        item *it = g_nm_ov_it;
        int px = 166, pw = 600, py = 162, ph = 164;
        nm_osd_fill(px - 2, py - 2, pw + 4, ph + 4, NM_O_POP_FRM);
        nm_osd_fill(px, py, pw, ph, NM_O_POP_PANEL);

        char vbuf[32];
        nm_item_value_str(it, vbuf, sizeof(vbuf));
        nm_text_fit_bg(px + 24, py + 12, tr(it->label), NM_O_TEXT, NM_O_POP_PANEL, 390);
        nm_text_rfit_bg(px + pw - 24, py + 12, vbuf, NM_O_AMBER, NM_O_POP_PANEL, 150);

        int cy = py + 92;
        nm_osd_rframe(192, cy - 22, 64, 44, 2, NM_O_POP_FRM);
        nm_text_c_bg(224, cy - 19, "-", NM_O_TEXT, NM_O_POP_PANEL);
        nm_osd_rframe(674, cy - 22, 64, 44, 2, NM_O_POP_FRM);
        nm_text_c_bg(706, cy - 19, "+", NM_O_TEXT, NM_O_POP_PANEL);

        int tx = 276, tw = 378;
        nm_osd_fill(tx, cy - 4, tw, 8, NM_O_SB_BORDER);
        int v = it->val ? *it->val : 0;
        int range = (it->max > it->min) ? (it->max - it->min) : 1;
        int pos = nm_clamp(((v - it->min) * tw) / range, 0, tw);
        if (it->min < 0 && it->max > 0) {
            int zpos = nm_clamp(((-it->min) * tw) / range, 0, tw);
            int bx = (pos < zpos) ? (tx + pos) : (tx + zpos);
            int bw = (pos < zpos) ? (zpos - pos) : (pos - zpos);
            if (bw > 0) nm_osd_fill(bx, cy - 4, bw, 8, NM_O_AMBER);
            nm_osd_fill(tx + zpos - 1, cy - 11, 2, 22, NM_OSD(150, 150, 150));
        } else if (pos > 0) {
            nm_osd_fill(tx, cy - 4, pos, 8, NM_O_AMBER);
        }
        nm_osd_fill(tx + pos - 6, cy - 16, 12, 32, NM_O_AMBER);

        /* Render compact 16px min/max/hint strip via g_band_buf & blit as 0xRRGGBBAA */
        memset(g_band_buf, 0, (size_t)pw * 26u * sizeof(u32));
        g_target(g_band_buf, 0, 0, pw, 26, pw);
        g_clip(0, 0, pw, 26);
        char mbuf[20];
        fmt_int(mbuf, it->min);
        g_textb(&F_SM, tx - px, 20, mbuf, RGB(115, 115, 115), 0);
        fmt_int(mbuf, it->max);
        g_textb_r(&F_SM, tx - px + tw, 20, mbuf, RGB(115, 115, 115), 0);
        g_textb_c(&F_SM, pw / 2, 20,
                  en ? "SET OK" : "SET 确定",
                  RGB(205, 205, 205), 0);
        g_band(g_band_buf, 0, 48);
        g_noclip();
        for (int j = 0; j < 26; j++) {
            u32 *dst = g_nm_fb_cur + (uint32_t)(py + 128 + j) * GX9_OSD_STRIDE + px;
            const u32 *src = g_band_buf + j * pw;
            for (int i = 0; i < pw; i++) {
                u32 c = src[i], a = c >> 24;
                if (a) {
                    u32 fg = (c << 8) | 0xffu;
                    dst[i] = (a >= 250u) ? fg : nm_osd_mix(NM_O_POP_PANEL, fg, a);
                }
            }
        }
    } else if (g_nm_ov == NM_OV_CONFIRM && g_nm_ov_it) {
        int px = 210, pw = 490, py = 152, ph = 186;
        nm_osd_fill(px - 2, py - 2, pw + 4, ph + 4, NM_O_POP_FRM);
        nm_osd_fill(px, py, pw, ph, NM_O_POP_PANEL);

        nm_text_cfit_bg(px + pw / 2, py + 14, tr(g_nm_ov_it->label), NM_O_TEXT, NM_O_POP_PANEL, pw - 32);
        for (int r = 0; r < 2; r++) {
            int ry = py + 70 + r * 52;
            int sel = (r == g_nm_ov_sel);
            u32 rbg = sel ? NM_O_AMBER : NM_O_POP_BG1;
            nm_osd_fill(px + 16, ry, pw - 32, 48, rbg);
            const char *lbl = (r == 0) ? (en ? "Yes" : "是") : (en ? "No" : "否");
            nm_text_c_bg(px + pw / 2, ry + 7, lbl, sel ? NM_O_INK : NM_O_TEXT, rbg);
        }
    } else if (g_nm_ov == NM_OV_VERINFO) {
        /* Dedicated Panasonic Stock "版本显示" Pure-Black Full-Screen Panel (1:1 Lumix native layout!) */
        nm_osd_fill(0, 0, NM_W, NM_H, NM_O_BG);
        /* Authentic factory bottom-left [↩] return button decoded from genuine GX9 left rail */
        nm_blit_stock_left_rail_osd(g_nm_fb_cur);
        nm_osd_fill(0, 0, 108, 422, NM_O_BG);

        nm_text_fit_bg(84, 30, tr("版本与机身信息"), NM_OSD(88, 156, 255), NM_O_BG, 520);

        /* Row 1: NOVA Firmware in Panasonic 2px orange badge frame */
        nm_text_fit_bg(84, 114, tr("NOVA 固件"), NM_O_TEXT, NM_O_BG, 340);
        const char *v_nova = "Ver.1.0.2D";
        int wn = nm_text_w(v_nova) + 34;
        nm_osd_rframe(776 - wn, 108, wn, 48, 3, NM_O_AMBER);
        nm_text_c_bg(776 - wn / 2, 114, v_nova, NM_O_TEXT, NM_O_BG);

        /* Row 2: Body Firmware in Panasonic 2px orange badge frame */
        nm_text_fit_bg(84, 188, tr("机身固件"), NM_O_TEXT, NM_O_BG, 340);
        const char *v_body = "Ver.1.5";
        int wb = nm_text_w(v_body) + 34;
        nm_osd_rframe(776 - wb, 182, wb, 48, 3, NM_O_AMBER);
        nm_text_c_bg(776 - wb / 2, 188, v_body, NM_O_TEXT, NM_O_BG);

        /* Row 3: Shutter Count */
        nm_text_fit_bg(84, 262, tr("快门次数"), NM_O_TEXT, NM_O_BG, 340);
        char sbuf[24];
        fmt_int(sbuf, (int)p_peek32(0x41e04));
        nm_text_rfit_bg(776, 262, sbuf, NM_O_VAL, NM_O_BG, 260);

        /* Row 4: Live Battery % + Voltage */
        nm_text_fit_bg(84, 336, tr("电池状态"), NM_O_TEXT, NM_O_BG, 340);
        const char *btxt = gx9_batt_text(1, 1);
        nm_text_rfit_bg(776, 336, btxt ? btxt : "--", NM_O_VAL, NM_O_BG, 320);
    }

    char fnote[96];
    const char *tmsg = 0;
    if (g_nm_toast_until != 0u && g_nm_toast[0]) {
        tmsg = g_nm_toast;
    } else if (feat_chip_text(fnote) == 3 && fnote[0] &&
               strcmp(fnote, "Settings will be saved when the menu closes") != 0 &&
               strcmp(fnote, "\xe8\x8f\x9c\xe5\x8d\x95\xe5\x85\xb3\xe9\x97\xad\xe5\x90\x8e\xe4\xbf\x9d\xe5\xad\x98\xe8\xae\xbe\xe7\xbd\xae") != 0) {
        tmsg = tr(fnote);
    }
    if (tmsg && tmsg[0]) {
        int bx = 170, bw = 570, by = 414, bh = 54;
        nm_osd_fill(bx - 2, by - 2, bw + 4, bh + 4, NM_O_POP_FRM);
        nm_osd_fill(bx, by, bw, bh, NM_O_TOAST_BG);
        nm_text_cfit_bg(bx + bw / 2, by + 9, tmsg, NM_O_AMBER, NM_O_TOAST_BG, bw - 28);
    }
}

/* Clean D-cache lines (DCCMVAC — clean ONLY, keeping FB0/FB1 warm in L1/L2 cache!)
 * over ONLY the active x = x0..863 columns of each row. */
static void nm_dcache_clean_active_cols(uint32_t cached_base, uint32_t x0_px)
{
    uint32_t byte_x0 = (x0_px * 4u) & ~31u;
    uint32_t byte_x1 = (GX9_OSD_W * 4u + 31u) & ~31u;
    for (uint32_t y = 0; y < GX9_OSD_H; y++) {
        uint32_t row_base = cached_base + y * (GX9_OSD_STRIDE * 4u);
        for (uint32_t off = byte_x0; off < byte_x1; off += 32u) {
            uint32_t va = row_base + off;
            __asm__ volatile ("mcr p15, 0, %0, c7, c10, 1" :: "r"(va) : "memory"); /* DCCMVAC */
        }
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

static uint32_t gx9_natmenu_render_to_backbuf(void)
{
    g_fb_idx ^= 1u;
    uint8_t bidx = g_fb_idx & 1u;
    uint32_t target_pa = bidx ? NOVA_FB1_PA : NOVA_FB0_PA;
    uint32_t cached_pa = target_pa & ~0x10000000u;
    u32 *fb = (u32 *)(unsigned long)cached_pa;

    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (g_hud_active_slot != 0u || io->nova_hud_pa != 0u) {
        g_hud_active_slot = 0u;
        g_last_hud_hash = 0u;
        io->nova_hud_pa = 0u;
    }
    g_hud_need_full_clear[0] = 1u;
    g_hud_need_full_clear[1] = 1u;
    g_hud_fb1_touched = 0u;

    nm_prepare_gcache();
    g_nm_fb_cur = fb;

    if (g_nm_ov == NM_OV_VERINFO) {
        g_nm_fb_rail_tag[bidx] = 0u;
        nm_draw_overlays_osd();
        nm_dcache_clean_active_cols(cached_pa, 0u);
        return target_pa;
    }

    /* 1. Left Root Rail (x = 0..121): cached per framebuffer so 99% of frames skip x=0..121 completely! */
    uint8_t want_rail_tag = (g_nm_focus == NM_F_RAIL && g_nm_ov == NM_OV_NONE) ? 2u : 1u;
    uint32_t clean_x0 = 122u;
    if (g_nm_fb_rail_tag[bidx] != want_rail_tag) {
        nm_osd_fill(0, 0, 122, NM_H, NM_O_BG);
        nm_blit_stock_left_rail_osd(fb);
        u32 cut_col = (want_rail_tag == 2u) ? NM_O_RAIL_YEL : NM_O_NOVA_DIM;
        nm_osd_fill(NM_RAIL_DIV_X, 0, NM_RAIL_DIV_W, NM_CUT_Y0 + 4, cut_col);
        nm_osd_fill(NM_RAIL_DIV_X, NM_CUT_Y1 - 3, NM_RAIL_DIV_W, NM_H - (NM_CUT_Y1 - 3), cut_col);
        nm_osd_fill(NM_CUT_X, NM_CUT_Y0, (NM_RAIL_DIV_X + NM_RAIL_DIV_W) - NM_CUT_X, 4, cut_col);
        nm_osd_fill(NM_CUT_X, NM_CUT_Y1 - 3, (NM_RAIL_DIV_X + NM_RAIL_DIV_W) - NM_CUT_X, 4, cut_col);
        nm_osd_fill(NM_CUT_X, NM_CUT_Y0, 5, NM_CUT_Y1 - NM_CUT_Y0 + 1, cut_col);
        nm_blit_baked_icon(&g_nm_rail_nova_ic, NM_NOVA_IC_CX, NM_NOVA_IC_CY, NM_O_NOVA_ACT, NM_O_BG);
        g_nm_fb_rail_tag[bidx] = want_rail_tag;
        clean_x0 = 0u;
    }

    /* Clear only the thin gutters around the 8 opaque rows (saves 1.22 MB of redundant black writes!) */
    nm_osd_fill(122, 0, NM_W - 122, NM_ROW_Y0, NM_O_BG);
    nm_osd_fill(122, NM_ROW_Y0 + NM_PAGE_ROWS * NM_ROW_H, NM_W - 122, NM_H - (NM_ROW_Y0 + NM_PAGE_ROWS * NM_ROW_H), NM_O_BG);
    nm_osd_fill(122, NM_ROW_Y0, NM_ROW_X - 122, NM_PAGE_ROWS * NM_ROW_H, NM_O_BG);
    nm_osd_fill(NM_ROW_X + NM_ROW_W, NM_ROW_Y0, NM_W - (NM_ROW_X + NM_ROW_W), NM_PAGE_ROWS * NM_ROW_H, NM_O_BG);

    /* 2. Right 8-Row x 58px Panasonic Zebra List (x = 127..782, y = 8..471) */
    if (g_nm_depth == 0) {
        for (int r = 0; r < NM_PAGE_ROWS; r++) {
            int ry = NM_ROW_Y0 + r * NM_ROW_H;
            int is_sel = (r == g_nm_cat_sel);
            int bar_on = (is_sel && g_nm_focus == NM_F_CAT);
            int rem_on = (is_sel && g_nm_focus == NM_F_RAIL);

            u32 bg = bar_on ? NM_O_AMBER : ((r & 1) ? NM_O_ZEBRA1 : NM_O_ZEBRA0);
            nm_osd_fill(NM_ROW_X, ry, NM_ROW_W, NM_ROW_H, bg);

            if (r < NM_NCATS) {
                u32 ic_col  = bar_on ? NM_O_INK : (rem_on ? NM_O_AMBER : NM_O_TEXT);
                u32 txt_col = bar_on ? NM_O_INK : (rem_on ? NM_O_AMBER : NM_O_TEXT);

                nm_blit_baked_icon(&g_nm_cat_baked[r], 184, ry + 29, ic_col, bg);
                nm_text_fit_bg(235, ry + 12, tr(g_nm_cats[r].title_zh), txt_col, bg, 530);
            }
        }
    } else {
        nm_level_t *lv = &g_nm_stk[g_nm_depth - 1];
        int sel = (g_nm_nitems > 0) ? nm_clamp(lv->sel, 0, g_nm_nitems - 1) : 0;
        int npages = (g_nm_nitems > 0) ? ((g_nm_nitems + NM_PAGE_ROWS - 1) / NM_PAGE_ROWS) : 1;
        int cur_page = sel / NM_PAGE_ROWS;
        int page_base = cur_page * NM_PAGE_ROWS;

        for (int r = 0; r < NM_PAGE_ROWS; r++) {
            int ry = NM_ROW_Y0 + r * NM_ROW_H;
            int idx = page_base + r;
            int is_sel = (idx < g_nm_nitems && idx == sel);
            int bar_on = (is_sel && g_nm_ov == NM_OV_NONE);

            u32 bg = bar_on ? NM_O_AMBER : ((r & 1) ? NM_O_ZEBRA1 : NM_O_ZEBRA0);
            nm_osd_fill(NM_ROW_X, ry, NM_ROW_W, NM_ROW_H, bg);

            if (idx < g_nm_nitems) {
                item *it = g_nm_items[idx];
                int dis = nm_item_is_disabled(it, 0);
                u32 txt_col = bar_on ? NM_O_INK : (dis ? NM_O_DIM :
                              (is_sel ? NM_O_AMBER : NM_O_TEXT));
                u32 val_col = bar_on ? NM_O_INK : (dis ? NM_O_DIM :
                              (is_sel ? NM_O_AMBER : NM_O_VAL));

                char vbuf[48];
                nm_item_value_str(it, vbuf, sizeof(vbuf));

                int has_val = (vbuf[0] != '\0');
                int lx = 150;
                if (it->type == IT_SUB) {
                    nm_osd_tri_right(150, ry + 28, 35, 16, txt_col, bg);
                    lx = 192;
                }

                int max_lw = has_val ? 404 : 590;
                const char *disp_lbl = tr(it->label);
                if (i18n_lang() == 1) {
                    if (strcmp(it->label, "Look") == 0) disp_lbl = "Film simulation";
                } else {
                    if (strcmp(it->label, "Look") == 0) disp_lbl = "胶片模拟";
                    else if (strcmp(it->label, "Strength") == 0) disp_lbl = "风格强度";
                    else if (strcmp(it->label, "Cinema") == 0) disp_lbl = "电影风格";
                    else if (strcmp(it->label, "Lumix-style") == 0) disp_lbl = "机身风格";
                    else if (strcmp(it->label, "Film colour") == 0) disp_lbl = "彩色胶片";
                    else if (strcmp(it->label, "Film B&W") == 0) disp_lbl = "黑白胶片";
                    else if (strcmp(it->label, "Creative") == 0) disp_lbl = "艺术风格";
                }
                nm_text_fit_bg(lx, ry + 12, disp_lbl, txt_col, bg, max_lw);

                if (has_val) {
                    int vw = nm_text_w(vbuf);
                    if (vw <= 124) {
                        nm_text_c_bg(710, ry + 12, vbuf, val_col, bg);
                    } else {
                        nm_text_rfit_bg(766, ry + 12, vbuf, val_col, bg, 220);
                    }
                }
            }
        }

        nm_draw_scrollbar_osd(npages, cur_page);
    }

    /* 3. Panasonic Choice / Slider / Confirm Popups & Toast */
    nm_draw_overlays_osd();

    /* Clean active D-cache columns without evicting FB0/FB1 from L1/L2 cache! */
    nm_dcache_clean_active_cols(cached_pa, clean_x0);
    return target_pa;
}

static void gx9_natmenu_render_and_flip(void)
{
    if (!g_nm_open || g_nm_delegated || g_nm_peek) return;
    uint32_t target_pa = gx9_natmenu_render_to_backbuf();
    g_nova_cur_fb_pa = target_pa;
    g_nm_cur_ready = 1u;
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    io->nova_osd_pa = target_pa;
    gx9_natmenu_commit_plane6_hw(target_pa);
}

#ifdef GX9_NM_RESTORE_PLAIN
#define p_plain_shooting real_p_plain_shooting
#undef GX9_NM_RESTORE_PLAIN
#endif
#ifdef GX9_NM_RESTORE_FWRITE
#define p_file_write real_p_file_write
#undef GX9_NM_RESTORE_FWRITE
#endif
#ifdef GX9_NM_RESTORE_FREMOVE
#define p_file_remove real_p_file_remove
#undef GX9_NM_RESTORE_FREMOVE
#endif

#endif /* GX9_NATMENU_INC */
