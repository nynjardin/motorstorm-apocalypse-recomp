/* Guest addresses and structure offsets that differ between the two executables of the title:
 *   - the disc EBOOT (BCES00484, work/BCES00484/recomp)            default
 *   - the 1.06 update EBOOT (BCES00484_106, work/BCES00484_106/)   -DPORT_V106=1
 * The two are different builds (docs/PROGRESS.md "Port de l'EBOOT 1.06"): every function moved and
 * some structures changed. scripts/addr_map.py maps the functions, scripts/addr_cand.py shows the
 * candidates; each entry below was checked by comparing the disassembly of both.
 *
 * A port hook is defined as port_hook_<disc address>; the 1.06 build renames it to the address of the
 * same function in 1.06 (scripts/func_hooks.py puts the call in the lifted function of that address,
 * from port/func_hooks_106.txt). */
#pragma once

#ifdef PORT_V106

/* hooks (disc address -> 1.06 address) */
#define port_hook_00B229CC port_hook_00AE0E68   /* the debug printf stub                          */
#define port_hook_0038A8D0 port_hook_0037CB28   /* NetGlobalData::SetLanOrWan                     */
#define port_hook_002EC270 port_hook_002C90FC   /* CommunityAction::Succeeded                     */
#define port_hook_002EC280 port_hook_002C910C   /* CommunityAction::HasError                      */
#define port_hook_003B5948 port_hook_003A7CA0   /* "logged into OTG"                              */
#define port_hook_002BD2D8 port_hook_0029D6D8   /* XpManager::AddChips                            */
#define port_hook_0082E4C8 port_hook_007BE808   /* Text::SetText(widget, text)                    */
#define port_hook_0054A4D0 port_hook_0051A43C   /* GameSearch screen: fills one row of the list   */
/* The disc's func_00EB3C24 (record -> network library) is inlined in 1.06 into func_003E9760
 * ("Sending game info"), which copies the record with func_003685D4(dst, record) at two sites. */
#define port_hook_00EB3C24 port_hook_003685D4
#define T_LAN_PUBLISH_LR1 0x003E9A20u
#define T_LAN_PUBLISH_LR2 0x003E9B60u

/* guest functions the port calls */
#define func_002D932C func_002B878C             /* profile of a player: (manager, player)         */
#define func_0028FEB8 func_002728B8             /* profile: start the save                        */
#define func_0082E4C8 func_007BE808             /* Text::SetText                                  */
#define func_0054A4D0 func_0051A43C             /* the title's own list row                       */

/* record of a LAN game, table of the games list (net_hooks.cpp "What a LAN game is") */
#define T_LAN_REC_NAME_END 0x38u                /* disc 0x34 : name buffer of 0x30 bytes at + 8   */
#define T_LAN_REC_PLAYERS  0xD0u                /* disc 0xCC                                      */
#define T_LAN_REC_SHOWN    0x100u               /* the count the 1.06 row prints ("%d/%d" with + 0xD8) */
#define T_TBL_NROWS        0xB4u                /* disc 0xBC                                      */
#define T_TBL_NCOLS        0xB8u                /* disc 0xC0                                      */
#define T_TBL_ROWS         0x114u               /* disc 0x11C                                     */
#define T_LAN_COL_MODE     2                    /* 1.06 row: 0 name, 1 players (the title's), 2 and 3 added by psarc_edits_106.json */
#define T_LAN_COL_TRACK    3
#define T_LAN_COL_BLANK    (-1)

/* The simulation clock (PORT_SIM_RT, main.cpp port_sim_clock_tick). The disc's static pointer to the clock's
 * owner has no 1.06 equivalent found: the owner is taken by an entry hook on the clock setup instead
 * (disc func_002D6F30 = 1.06 func_002B5EB8, r3 = owner; port/func_hooks_106.txt). */
#define T_SIM_OWNER_VTABLE  0x0102B690u         /* disc 0x01188348 (constructor func_002B5C64)    */
#define T_SIM_OWNER_PTR     0u                  /* disc 0x014E3D10; 0 = from the hook only         */
#define T_SIM_DT_CLAMP      0x001B2644u         /* disc 0x001DA384: float 0.04, then double 0.04 at + 4 (func_001B2660) */
#define T_SIM_SNAP_1        0x00DAC0C8u         /* disc 0x00EC8A80: low bound of the 1/30 s snap (func_00DAC0E0) */
#define T_SIM_SNAP_2        0x00DAC408u         /* none on the disc: second copy of the snap in 1.06 (func_00DAC420) */
#define T_RACE_CLOCK        0x01339CD4u         /* disc 0x014FC348: race seconds, float; func_006F404C (disc func_00739540) adds the frame's dt;
                                                   0 in the menus, still while paused (main.cpp frame_limit) */

/* the table of the title's texts (port/pad_glyphs.cpp); set by func_004CCB84 */
#define T_TEXT_TABLE_PTR    0x012EA998u

/* NetGlobalData */
#define T_NGD_NETMODE    0xD6Cu                 /* disc 0xC40 : LanOrWan word                     */
#define T_NGD_GUARD_IDX  0xE78u                 /* disc 0xD48                                     */
#define T_NGD_GUARD_OFS  0xE6Bu                 /* disc 0xD3B                                     */
#define T_OTG_LOGGED_ADDR 0x01318ACAu           /* disc 0x014D9F66, byte: "logged into OTG"       */
#define T_APP_GLOBAL_ADDR 0x012ECE5Cu           /* disc 0x0144FB4C, pointer to the application    */
#define T_SPURS_KICK_LR   0x007E8A44u           /* disc 0x00857F9C                                */

/* manager = [[[global] + 0x298] + 0xD8] (disc: [[[[global] + 0x29C] + 0x294] + 0x84]) */
#define T_PROFILE_MANAGER_CHAIN(rd, g) \
    (((g) ? rd((g) + 0x298u) : 0u) ? rd(rd((g) + 0x298u) + 0xD8u) : 0u)

#else

#define T_NGD_NETMODE    0xC40u
#define T_NGD_GUARD_IDX  0xD48u
#define T_NGD_GUARD_OFS  0xD3Bu
#define T_OTG_LOGGED_ADDR 0x014D9F66u
#define T_APP_GLOBAL_ADDR 0x0144FB4Cu
#define T_SPURS_KICK_LR   0x00857F9Cu

#define T_LAN_REC_NAME_END 0x34u
#define T_LAN_REC_PLAYERS  0xCCu
#define T_LAN_REC_SHOWN    0u                   /* none: the disc row prints + 0xCC               */
#define T_TBL_NROWS        0xBCu
#define T_TBL_NCOLS        0xC0u
#define T_TBL_ROWS         0x11Cu
#define T_LAN_COL_MODE     1                    /* disc row: 0 name, 2 players, 3 an empty string, 4 an "X" */
#define T_LAN_COL_TRACK    3
#define T_LAN_COL_BLANK    4

#define T_SIM_OWNER_VTABLE  0x01188348u
#define T_SIM_OWNER_PTR     0x014E3D10u
#define T_SIM_DT_CLAMP      0x001DA384u
#define T_SIM_SNAP_1        0x00EC8A80u
#define T_SIM_SNAP_2        0u
#define T_RACE_CLOCK        0x014FC348u

#define T_PROFILE_MANAGER_CHAIN(rd, g) \
    ((((g) ? rd((g) + 0x29Cu) : 0u) ? rd(rd((g) + 0x29Cu) + 0x294u) : 0u) ? \
        rd(rd(rd((g) + 0x29Cu) + 0x294u) + 0x84u) : 0u)

#endif
