"""Hand-picked PC -> Doom 64 texture entries (with reasons) and the role rules.

`python tools/texmap_hand.py` merges these into data/texture_map.json (hand entries replace
automatic ones; entries already hand-edited in the JSON are kept unless listed here).
After the first merge the JSON is the source of truth: edit it directly, or edit this file
and re-run.  Every entry: "tex" (Doom 64 texture), "why" (short reason), optional per-role
picks ("step", "pitedge", "upper", "door", "mid2", "pitedge_<liquid>") and "pitedge_keep"."""
import json
import os
import sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DST = os.path.join(HERE, "data", "texture_map.json")

W = {
    # ---- rock / stone
    "ASHWALL2": ("C67", "dark volcanic rock -> D64 dark rough stones"),
    "ASHWALL3": ("C65", "dark brown rock -> D64 brown rock"),
    "ASHWALL4": ("C67", "dark rock"), "ASHWALL6": ("C65", "brown rock"), "ASHWALL7": ("C67", "dark rock"),
    "ROCK1": ("C56", "dark grey cobbles -> D64 grey cobblestones"),
    "ROCK2": ("C401", "green-grey cobbles -> D64 grey-green rock"),
    "ROCK3": ("C55", "dark cobbles -> D64 cobblestones"),
    "ROCK4": ("C56", "grey cobbles"), "ROCK5": ("C65", "brown rock -> D64 brown rock"),
    "SP_ROCK1": ("C17", "grey rubble rock -> D64 broken stone"),
    "STONE": ("C44", "grey stone blocks -> D64 grey stone blocks"),
    "STONE2": ("C44", "grey stone blocks -> D64 grey stone blocks"),
    "STONE3": ("C43", "dark mossy stone blocks -> D64 dark stone blocks"),
    "STONE4": ("C66", "light grey rough stone -> D64 light concrete stone"),
    "STONE5": ("C66", "grey cracked stone -> D64 light stone"),
    "STONE6": ("C65", "brown cracked stone -> D64 brown rock"),
    "STONE7": ("C65", "brown stone"),
    "TANROCK2": ("C65", "tan rock"), "TANROCK3": ("C65", "tan rock"), "TANROCK4": ("C403", "tan earth rock"),
    "TANROCK5": ("C403", "tan earth rock"), "TANROCK7": ("C65", "tan rock"), "TANROCK8": ("C403", "tan rock"),
    # ---- brick / wood
    "BIGBRIK1": ("C50", "brown big bricks -> D64 brick"),
    "BIGBRIK2": ("C44", "grey big bricks -> D64 grey stone blocks"),
    "BIGBRIK3": ("C50", "brown bricks with light strip -> D64 brick"),
    "BRICK10": ("C108", "mossy green brick -> D64 mossy green stone"),
    "BROVINE2": ("C44B", "brown wall with vines -> D64 stone with green vines"),
    "BROWN1": ("C46", "brown vertical panels -> D64 dark wooden planks", {"step": "C65"}),
    "BROWN96": ("C46", "brown panels -> D64 dark wooden planks", {"step": "C65"}),
    "BROWN144": ("C403", "brown earth/wood -> D64 brown earth (was C77 gold star lattice: wrong)",
                 {"step": "C65"}),
    "BROWNHUG": ("C64", "narrow dark-brown trim -> D64 dark rust brown (was C86 planks)", {"step": "C65"}),
    "BROWNGRN": ("C109", "brown/green slimy wall -> D64 dark mossy stone (was C301, a 32px trim)"),
    "BROWNPIP": ("SPACECI", "brown wall with pipes -> D64 rust horizontal pipe bands"),
    "WOOD1": ("C86", "wooden panels -> D64 wooden planks"),
    "WOOD3": ("C86", "wood"), "WOOD4": ("C86", "wood"), "WOOD5": ("C87", "wood"),
    "WOOD6": ("C86", "vertical planks -> D64 planks"),
    "WOOD7": ("C87", "wood"), "WOOD8": ("C87", "vertical planks -> D64 planks"),
    "WOOD9": ("C87", "vertical planks -> D64 planks"),
    "WOOD10": ("C87", "wooden crate wall -> D64 planks"),
    "WOOD12": ("C86", "wood"),
    "WOODMET1": ("C102", "wood with iron bands -> D64 banded wood"),
    "WOODMET4": ("C102B", "wood with iron and blood -> D64 banded wood"),
    "PANCASE2": ("C86", "wooden case -> D64 planks", {"step": "CASFL94"}),
    "ZIMMER1": ("C201", "green moss rock -> D64 green-grey rock"),
    "ZIMMER2": ("C201", "green moss rock -> D64 green-grey rock"),
    "ZIMMER4": ("C403", "brown moss -> D64 brown earth"),
    # ---- green marble / gothic
    "GSTONE1": ("C108", "green stone blocks -> D64 green mossy stone blocks (was HELLAQ, a face)"),
    "GSTONE2": ("C108", "green stone blocks with red trim -> D64 green stone blocks"),
    "GSTFONT1": ("C308", "green stone fountain face -> D64 green stone face"),
    "GSTGARG": ("C306", "green stone gargoyle -> D64 green gargoyle face"),
    "GSTLION": ("C308", "green stone lion face -> D64 green stone face"),
    "GSTSATYR": ("C302", "green stone satyr face -> D64 stone face"),
    "GSTVINE1": ("C44B", "green stone with vines -> D64 stone with vines"),
    "GSTVINE2": ("C44B", "green stone with vines -> D64 stone with vines"),
    "MARBLE1": ("C108", "green marble blocks -> D64 green stone blocks"),
    "MARBLE2": ("C108", "green marble -> D64 green stone blocks"),
    "MARBLE3": ("C109", "green marble panels -> D64 dark green stone"),
    "MARBLOD1": ("C109", "green marble with blood -> D64 dark green stone", {"pitedge": "HELLAN",
                                                                              "pitedge_keep": True}),
    "MARBFACE": ("C59", "marble pentagram face -> D64 stone pentagram"),
    "MARBFAC2": ("C306", "green marble demon face -> D64 green demon face"),
    "MARBFAC3": ("C306", "marble demon face"),
    "MARBFAC4": ("C42", "grey marble face -> D64 grey demon face"),
    "MARBGRAY": ("HELLAF", "grey cracked marble -> D64 cracked marble (was HELLAS, a demon symbol)",
                 {"step": "HELLAB"}),
    "SP_DUDE1": ("C108", "hanging bodies on green stone -> plain D64 green stone (no corpse art)"),
    "SP_DUDE2": ("C108", "hanging bodies on green stone -> plain D64 green stone"),
    "SP_DUDE4": ("C108", "hanging body on green stone -> plain D64 green stone"),
    "SP_DUDE5": ("C108", "hanging body on green stone"), "SP_DUDE7": ("C108", "bodies on stone"),
    "SP_DUDE8": ("C108", "bodies on stone"),
    "SP_FACE1": ("H26", "tan face mosaic -> D64 tan demon face"),
    "SP_FACE2": ("H28", "red flesh face -> D64 red/tan flesh panel"),
    "SP_HOT1": ("C4", "red-hot bricks -> D64 red brick", {"pitedge_keep": True}),
    "SKINFACE": ("H112", "flesh with faces -> D64 organic flesh"),
    "DBRAIN1": ("H113", "brain -> D64 organic blobs"),
    "BLODRIP1": ("BLOODA", "blood drip -> D64 blood"),
    "BFALL1": ("BLOODA", "bloodfall -> D64 blood"), "BFALL2": ("BLOODA", "bloodfall"),
    "BFALL3": ("BLOODA", "bloodfall"), "BFALL4": ("BLOODA", "bloodfall"),
    "FIRELAVA": ("CASFL98", "lava wall -> D64 cracked lava (was SLUDGEA)"),
    "FIRELAV2": ("CASFL98", "lava wall"), "FIRELAV3": ("CASFL98", "lava wall"),
    "FIREMAG1": ("BLOODA", "molten red -> D64 red liquid"),
    "BRNPOIS": ("SPACECD", "brown wall with poison sign -> D64 hazard-stripe panel"),
    # ---- tech
    "BRONZE1": ("C53", "dark bronze riveted metal -> D64 rust riveted metal"),
    "BRONZE2": ("C53", "bronze metal -> D64 rust riveted metal"),
    "BRONZE3": ("C53", "bronze metal -> D64 rust riveted metal"),
    "BRONZE4": ("C53", "bronze with lights -> D64 rust riveted metal (also D64's commonest riser)"),
    "METAL": ("SPACEBG", "dark metal panels -> D64 rust panel"),
    "METAL1": ("SPACEBA", "octagon metal -> D64 hex panel"),
    "METAL2": ("SPACEC", "dark green seamed metal -> D64 grey-green metal"),
    "METAL3": ("SPACEBH", "dark metal panel -> D64 rust panel"),
    "METAL4": ("SPACEC", "dark metal -> D64 grey-green metal"),
    "METAL5": ("SPACEC", "dark metal -> D64 grey-green metal"),
    "METAL6": ("SPACEC", "metal with light strip -> D64 grey-green metal"),
    "METAL7": ("SPACEC", "metal with light strip -> D64 grey-green metal"),
    "SUPPORT2": ("SPACEBE", "silver support column -> D64 32px metal support (was SPACECL mesh)"),
    "SUPPORT3": ("SPACEBD", "brown riveted support -> D64 32px metal support"),
    "PIPES": ("SPACECC", "vertical pipes -> D64 vertical tubes"),
    "PIPEWAL1": ("SPACECI", "brown pipe wall -> D64 rust horizontal pipe bands"),
    "PIPEWAL2": ("SPACECI", "brown pipe wall -> D64 rust horizontal pipe bands"),
    "SHAWN1": ("SPACEAQ", "shiny silver UAC metal -> D64 light ribbed panel"),
    "SHAWN2": ("SPACEAC", "shiny silver metal -> D64 light ribbed metal", {"step": "SPACEAQ"}),
    "SHAWN3": ("SPACEAQ", "silver metal -> D64 light ribbed panel"),
    "STARG3": ("SPACEAW", "silver tech -> D64 vertical-ribbed light metal"),
    "STARGR1": ("SPACEAW", "grey tech -> D64 vertical-ribbed light metal"),
    "STARGR2": ("SPACEAT", "grey tech with panel -> D64 computer panel"),
    "STARG1": ("SPACEAW", "grey tech"), "STARG2": ("SPACEAW", "grey tech"),
    "STARTAN2": ("SPACEBI", "tan tech panels -> D64 rust/tan panel"),
    "STARTAN3": ("SPACEBI", "tan tech panels -> D64 rust/tan panel"),
    "STARBR2": ("SPACEBI", "tan tech"),
    "TEKGREN1": ("SPACECD", "green tech with hazard -> D64 hazard-stripe panel"),
    "TEKGREN2": ("SPACEC", "green tech -> D64 grey-green metal"),
    "TEKGREN3": ("SPACECA", "green tech"), "TEKGREN4": ("SPACECA", "green tech -> D64 green panel"),
    "TEKGREN5": ("SPACECA", "green tech"),
    "TEKWALL1": ("SPACEBQ", "computer circuitry -> D64 circuit panel"),
    "TEKWALL4": ("SPACEBQ", "brown circuitry -> D64 circuit panel"),
    "TEKWALL6": ("SPACEBK", "tech wall -> D64 machine panel"),
    "TEKBRON2": ("SPACEBS", "bronze tech lift side -> D64 machinery (D64 lift-side art)"),
    "TEKBRON1": ("SPACEBS", "bronze tech -> D64 machinery"),
    "PLAT1": ("SPACEBS", "lift side -> D64 machinery (used on D64 lifts)"),
    "MODWALL3": ("SPACEAK", "grey modular panels -> D64 framed panel"),
    "SPACEW3": ("SMONDA", "computer readouts -> D64 animated monitor"),
    "SPACEW4": ("SPACEAP", "grey screwed panel -> D64 riveted panel"),
    "SILVER2": ("SPACEAS", "silver with blue windows -> D64 panel with screen window"),
    "SILVER3": ("SPACEAT", "silver computer panel -> D64 computer panel"),
    "SILVER1": ("SPACEAW", "silver tech"),
    "COMPBLUE": ("SPACEBQ", "blue computer grid -> D64 blue circuit panel"),
    "COMPSPAN": ("SPACEBE", "narrow grey support -> D64 32px metal support"),
    "COMPSTA1": ("SMONAA", "computer station -> D64 animated monitor"),
    "COMPSTA2": ("SMONBA", "computer station -> D64 animated monitor"),
    "COMPTALL": ("SPACEAT", "computer bank -> D64 computer panel"),
    "COMPWERD": ("SMONCA", "computers -> D64 animated monitor"),
    "CRATE1": ("CASF80", "brown crate -> D64 crate box art"),
    "CRATE2": ("CASF80", "grey crate -> D64 crate box art"),
    "CRATE3": ("CASF80", "crate -> D64 crate box art"),
    "CRATELIT": ("CASF80", "crate with light -> D64 crate box art"),
    "CRATINY": ("CASF80", "small crates -> D64 crate box art"),
    "CRATWIDE": ("CASF80", "crates -> D64 crate box art"),
    # ---- lights (narrow strips)
    "LITE3": ("SPACEBO", "white light strip -> D64 16px light column", {"step": "SPACEAN"}),
    "LITE5": ("SPACEBO", "light strip -> D64 16px light column"),
    "LITEBLU1": ("STRAKB", "blue light strip -> D64 animated blue light strip"),
    "LITEBLU4": ("STRAKB", "blue light strip -> D64 animated blue light strip", {"step": "SPACECN"}),
    # ---- steps (32x16 risers) -> textures Doom 64 itself uses on risers
    "STEP1": ("C53", "tan riser -> D64 riveted rust riser (D64's commonest riser)"),
    "STEP2": ("C53", "tan riser -> D64 riveted rust riser"),
    "STEP3": ("SPACEAQ", "grey riser -> D64 tech riser"),
    "STEP4": ("SPACEAQ", "grey metal riser -> D64 tech riser"),
    "STEP5": ("C53", "riser -> D64 riveted rust riser"),
    "STEP6": ("C53", "brown riser -> D64 riveted rust riser (was SPACEB plain)"),
    "STEPLAD1": ("SPACEAN", "ladder steps -> D64 horizontal ribbed metal"),
    "STEPTOP": ("SPACEAN", "step top"),
    # ---- doors / tracks / signs (functional)
    "BIGDOOR1": ("SDOORB", "UAC grey door -> D64 tech door"),
    "BIGDOOR2": ("SDOORA", "grey tech door -> D64 tech door"),
    "BIGDOOR3": ("SDOORC", "green tech door -> D64 tech door"),
    "BIGDOOR4": ("SDOORE", "brown tech door -> D64 rust tech door"),
    "BIGDOOR5": ("C102", "wooden door with iron bands -> D64 banded wood"),
    "BIGDOOR6": ("C102", "wooden door -> D64 banded wood"),
    "BIGDOOR7": ("C102B", "wooden skull door -> D64 banded wood"),
    "DOOR1": ("SDOORE", "small door -> D64 tech door"), "DOOR3": ("SDOORE", "small door -> D64 tech door"),
    "EXITDOOR": ("SDOORE", "exit door -> D64 tech door"),
    "SPCDOOR1": ("SDOORFA", "space door -> D64 space door"), "SPCDOOR2": ("SDOORFB", "space door"),
    "SPCDOOR3": ("SDOORGA", "space door"), "SPCDOOR4": ("SDOORGB", "space door"),
    "DOORTRAK": ("CTRAK0", "door track -> D64 door track"),
    "DOORSTOP": ("CTRAK1", "door stop -> D64 door track"),
    "DOORBLU": ("CBTRAKA", "blue key frame -> D64 blue key track"),
    "DOORBLU2": ("CBTRAKA", "blue key frame -> D64 blue key track"),
    "DOORRED": ("CRTRAKA", "red key frame -> D64 red key track"),
    "DOORRED2": ("CRTRAKA", "red key frame -> D64 red key track"),
    "DOORYEL": ("CYTRAKA", "yellow key frame -> D64 yellow key track"),
    "DOORYEL2": ("CYTRAKA", "yellow key frame -> D64 yellow key track"),
    "EXITSIGN": ("SEXIT", "exit sign -> D64 exit sign"),
    "SFALL1": ("SLIMEA", "slimefall -> D64 slime"), "SFALL2": ("SLIMEA", "slimefall"),
    "SFALL3": ("SLIMEA", "slimefall"), "SFALL4": ("SLIMEA", "slimefall"),
    # ---- two-sided middles (masked)
    "MIDGRATE": ("C88", "grate -> D64 masked grid grate"),
    "MIDSPACE": ("C500", "window grid -> D64 masked window grid"),
    "MIDBARS1": ("C97", "bars -> D64 masked bars"), "MIDBARS3": ("C97", "bars -> D64 masked bars"),
    "MIDBRN1": ("C97", "brown bars -> D64 masked bars"), "MIDBRONZ": ("C88", "bronze grate -> D64 masked grate"),
    "BRNSMAL1": ("C88", "small window grate -> D64 masked grate"),
    "BRNSMAL2": ("C88", "small window grate -> D64 masked grate"),
    "BRNSMALC": ("C88", "small window grate -> D64 masked grate"),
    "BRNSMALL": ("C88", "small window grate -> D64 masked grate"),
    "BRNSMALR": ("C88", "small window grate -> D64 masked grate"),
}

F = {
    "CEIL1_1": ("CASFL94", "wooden ceiling -> D64 wood planks"),
    "CEIL1_2": ("SFLATCH", "light fixture -> D64 round light"),
    "CEIL1_3": ("SFLATCH", "light fixture -> D64 round light"),
    "CEIL3_3": ("HFL17", "plain brown -> D64 plain brown"),
    "CEIL3_5": ("SDFLTAB", "grey metal ceiling -> D64 light grey metal"),
    "CEIL4_2": ("CASFL9", "blue tiles -> D64 blue tile"),
    "CEIL4_3": ("CASFL9", "blue tiles -> D64 blue tile"),
    "CEIL5_1": ("CASF12", "dark grey -> D64 dark grey tiles"),
    "CEIL5_2": ("CASFL56", "dark brown -> D64 brown"),
    "CRATOP1": ("CASF80", "crate top -> D64 crate top"),
    "CRATOP2": ("CASF80", "crate top -> D64 crate top"),
    "DEM1_5": ("CASFL53", "green marble -> D64 green-grey stone tiles"),
    "DEM1_6": ("CASFL53", "green marble -> D64 green-grey stone tiles"),
    "FLAT1": ("CASFL27", "grey stone tiles -> D64 grey tiles"),
    "FLAT14": ("CASFL9", "blue -> D64 blue tile"),
    "FLAT17": ("SFLATAP", "ceiling light panel -> D64 white light square"),
    "FLAT2": ("SFLATAP", "ceiling light panel -> D64 white light square"),
    "FLAT18": ("SFLATA", "grey -> D64 light tile"), "FLAT19": ("SFLATAB", "grey -> D64 light grey"),
    "FLAT20": ("SFLATAJ", "grid tiles -> D64 grid tiles"),
    "FLAT22": ("SFLATCH", "blue round light -> D64 round light"),
    "FLAT23": ("SDFLTAB", "brushed metal -> D64 light grey metal"),
    "FLAT5": ("CASF201", "brown hex tiles -> D64 brown cross tiles"),
    "FLAT1_1": ("CASFL99", "brown cobbles -> D64 tan cobblestone"),
    "FLAT5_1": ("CASFL94", "wood floor -> D64 wood planks"),
    "FLAT5_2": ("CASFL96", "wood floor -> D64 wood planks"),
    "FLAT5_3": ("HFL13", "dark red -> D64 reddish-brown"),
    "FLAT5_5": ("CASFL94", "brown planks -> D64 wood planks"),
    "FLAT5_7": ("CASFL3", "grey rocks -> D64 grey rocks"),
    "FLAT5_8": ("CASFL3", "grey rocks -> D64 grey rocks"),
    "FLOOR0_1": ("CASFL96", "brown wood tiles -> D64 wood"),
    "FLOOR0_2": ("CASFL94", "brown wood tiles -> D64 wood"),
    "FLOOR1_6": ("HFL13", "red -> D64 reddish-brown"),
    "FLOOR3_3": ("CASF104", "green-brown dirt -> D64 olive dirt"),
    "FLOOR4_6": ("CASF70", "brown tiles -> D64 brown"),
    "FLOOR4_8": ("CASFL8", "grey hex tiles -> D64 grey bordered tile"),
    "FLOOR5_1": ("CASFL8", "grey tiles -> D64 grey bordered tile"),
    "FLOOR5_2": ("CASF201", "brown tiles -> D64 brown tiles"),
    "FLOOR5_3": ("CASF201", "brown tiles -> D64 brown tiles"),
    "FLOOR5_4": ("CASF70", "brown -> D64 brown"),
    "FLOOR6_2": ("CASF50", "black gravel -> D64 dark gravel"),
    "FLOOR7_1": ("CASFL55", "brown dirt -> D64 brown dirt"),
    "FLOOR7_2": ("CASFL57", "green moss -> D64 olive grass"),
    "GRASS1": ("CASFL57", "grass -> D64 olive grass"), "GRASS2": ("CASFL58", "grass -> D64 grass"),
    "GRNLITE1": ("SFLATCH", "green lights -> D64 round light"),
    "GRNROCK": ("CASFL3", "green-grey cobbles -> D64 grey rocks"),
    "MFLR8_1": ("CASFL21", "grey stone slabs -> D64 grey stone"),
    "MFLR8_4": ("CASFL22", "grey stone -> D64 grey stone"),
    "RROCK10": ("CASFL99", "brown cobbles -> D64 tan cobblestone"),
    "RROCK11": ("CASFL99", "tan flagstones -> D64 tan cobblestone"),
    "RROCK13": ("CASFL3", "dark cobbles -> D64 grey rocks"),
    "RROCK14": ("CASFL56", "brown bricks -> D64 brown"),
    "RROCK16": ("CASFL55", "dirt -> D64 brown dirt"),
    "SFLR6_4": ("HFL13", "red tentacles -> D64 reddish-brown"),
    "SLIME13": ("CASFL53", "green brick floor -> D64 green-grey stone tiles"),
    "SLIME14": ("SDFLTC", "grey riveted metal -> D64 bolted grey metal"),
    "SLIME15": ("SFLATD", "grey riveted metal -> D64 riveted plate"),
    "STEP1": ("CASFL5", "wooden slats -> D64 dark slats"),
    "STEP2": ("CASFL5", "wooden slats -> D64 dark slats"),
    "TLITE6_1": ("SFLATAP", "diamond light -> D64 white light square"),
    "TLITE6_4": ("SFLATAP", "diamond light -> D64 white light square"),
    "TLITE6_5": ("SFLATCH", "round lights -> D64 round light"),
    "TLITE6_6": ("SFLATCH", "round lights -> D64 round light"),
}

SWITCHES = {
    "SW1BRNGN": ("SWXCA", "C109", "brown/green wall switch -> castle skull switch on mossy stone"),
    "SW1GSTON": ("SWXCLA", "C108", "green stone switch -> green skull switch on green stone"),
    "SW1MET2": ("SWXSAA", "SPACEC", "metal switch -> tech dial switch on grey-green metal"),
    "SW1ROCK": ("SWXCKLA", "C401", "rock switch -> green demon switch on rock"),
    "SW1WOOD": ("SWXCA", "C46", "wood switch -> castle skull switch on planks"),
}

# family rules for Doom 1/2 names that no converted map uses yet (first match wins)
FAMILY_W = [
    (r"^PANBOOK", "C21", "bookcase"), (r"^(PANEL|PANBORD|PANCASE|PANBLACK|PANRED|PANBLUE)", "C46", "wood panels"),
    (r"^(BRICK|BIGBRIK|BRICKLIT)", "C50", "brick"), (r"^SLAD", "C109", "slimy stone"),
    (r"^(GRAY|BSTONE|ZZWOLF)", "C44", "grey stone"), (r"^(CEMENT|STUCCO|ICKWALL|ICKDOOR)", "C66", "light stone/concrete"),
    (r"^(SKIN|SK_|SKS|SLOPPY|SKULWAL)", "H112", "flesh"), (r"^ZZZFACE", "C42", "face"),
    (r"^(MARB|GST|SP_DUDE)", "C108", "green stone"), (r"^REDWALL", "C4", "red brick"),
    (r"^(ZIMMER)", "C201", "moss rock"), (r"^TANROCK", "C65", "tan rock"), (r"^CRACKLE", "CASFL98", "lava cracks"),
    (r"^(PIPE)", "SPACECC", "pipes"), (r"^MODWALL", "SPACEAK", "modular panel"), (r"^COMPUTE", "SMONEA", "computer"),
    (r"^(TEKLITE|LITE)", "SPACEBO", "light strip"), (r"^TEKBRON", "SPACEBS", "machinery"),
    (r"^(SPACEW|COMPOHSO|COMPTILE|COMP)", "SPACEAT", "computer panel"), (r"^SILVER", "SPACEAW", "silver tech"),
    (r"^BRWINDOW", "C500", "window"), (r"^(BROWN|BRN|BROVINE)", "C46", "brown wall"),
    (r"^(METAL|BRONZE)", "SPACEC", "metal"), (r"^WOOD", "C86", "wood"), (r"^ASHWALL", "C67", "dark rock"),
    (r"^(ROCK|STONGARG|STONPOIS)", "C56", "rock"), (r"^STONE", "C44", "stone"), (r"^SUPPORT", "SPACEBE", "support"),
    (r"^(STAR|SHAWN|TEK)", "SPACEAW", "tech"), (r"^(NUKE|NUKESLAD)", "SLIMEA", "nukage"),
    (r"^(FIRE)", "BLOODA", "fire/lava"), (r"^(BLOD|BFALL)", "BLOODA", "blood"),
]
FAMILY_F = [
    (r"^FLOOR0", "CASFL96", "wood"), (r"^FLOOR1", "CASFL27", "tiles"), (r"^FLOOR3", "CASF104", "dirt"),
    (r"^FLOOR4", "CASFL8", "tiles"), (r"^FLOOR5", "CASF201", "tiles"), (r"^FLOOR6", "CASF50", "dark"),
    (r"^FLOOR7", "CASFL55", "dirt"), (r"^CEIL", "SDFLTAB", "ceiling metal"), (r"^(FLAT|CONS)", "SFLATA", "tech floor"),
    (r"^RROCK", "CASFL99", "rock floor"), (r"^SLIME1[3-6]", "SDFLTC", "metal floor"), (r"^MFLR", "CASFL21", "stone"),
    (r"^SFLR", "SDFLTC", "metal floor"), (r"^TLITE", "SFLATCH", "light"), (r"^DEM", "CASFL53", "marble"),
    (r"^GRASS", "CASFL57", "grass"), (r"^GRN", "CASFL3", "rock"), (r"^CRATOP", "CASF80", "crate"),
]

ROLE_RULES = {
    "_comment": "Context rules. pitedge: lower walls of a liquid pit, by liquid and by the theme of the "
                "wall pick (C=castle, S=tech, H=hell, HELLA=marble); values are the textures Doom 64's own "
                "maps put around that liquid (tools/mine_d64_roles.py). step_pool: Doom 64's own riser "
                "set, used when the wall pick is a narrow trim or decorative art. masked: transparent "
                "textures allowed on 2-sided middles.",
    "themes": {
        "rock": ["C65", "C67", "C17", "C16", "C401", "C403", "C402", "C405", "C201", "C76", "C75"],
        "greystone": ["C44", "C43", "C66", "C57", "C55", "C56", "C45", "C47"],
        "greenstone": ["C108", "C109", "C44B", "C306", "C308", "C302", "C59", "C42"],
        "liquid": ["BLOODA", "SLIMEA", "WATERA", "SLUDGEA", "CASFL98", "WFALL"],
    },
    "pitedge": {
        "nukage": {"castle": "C201", "tech": "SFLATBF", "hell": "H113", "marble": "C201", "rock": "C201",
                   "greystone": "C201", "greenstone": "C201", "liquid": "keep"},
        "water": {"castle": "C8", "tech": "C44", "hell": "HELLAB", "marble": "HELLAB", "rock": "C8",
                  "greystone": "C44", "greenstone": "keep", "liquid": "keep"},
        "lava": {"castle": "C10", "tech": "SPACECD", "hell": "C65", "marble": "HELLAB", "rock": "C65",
                 "greystone": "C45", "greenstone": "keep", "liquid": "keep"},
        "sludge": {"castle": "C401", "tech": "C53", "hell": "H56", "marble": "C401", "rock": "C401",
                   "greystone": "C401", "greenstone": "C401", "liquid": "keep"},
    },
    "step_pool": ["C10", "C53", "SPACECN", "SPACEAQ", "SPACEAP", "HELLAB", "SPACEAG", "CASFL94", "C44",
                  "C50", "C65", "HELLAAA", "C8", "SPACEAR", "HELLAH", "H52", "HELLAC", "C37", "SPACEC",
                  "C89", "HELLAE", "C90", "C201", "C401", "H56", "C66", "C12", "SFLATBF", "H113"],
    "masked": ["C88", "C500", "C97", "C98"],
}


# Brutal Doom 64 names whose pixel match is not Doom 64 art (BD64/Absolution-only textures) or
# picked the wrong thing.  Applied on top of data/bd64_texture_map.json for the BD64 set only.
BD64_W = {
    "BFALL1": ("SPACEAT", "BD64 art under this name is a computer panel -> D64 computer panel"),
    "FIREMAG1": ("SPACEAT", "BD64 art under this name is a computer panel -> D64 computer panel"),
    "BLODRIP1": ("SPACEBO", "BD64 art under this name is a coloured light column -> D64 light column"),
    "DBRAIN1": ("C306", "BD64 art under this name is demon faces -> D64 demon face"),
    "CRATE001": ("CASF80", "stacked crates -> D64 crate box art"), "CRATE002": ("CASF80", "crate -> D64 crate"),
    "CRATE003": ("CASF80", "crate -> D64 crate"), "CRATE006": ("CASF80", "crates -> D64 crate"),
    "CRATE007": ("CASF80", "crates -> D64 crate"),
    "SW1EXIT": ("SPACEAT", "BD64 exit switch panel -> switch overlay on a D64 computer panel"),
    "SW1METAL": ("SPACEC", "BD64 metal switch column -> switch overlay on D64 grey-green metal"),
    "SW1GRAY1": ("C44", "BD64 grey switch wall -> switch overlay on D64 grey stone"),
    "SW1SKIN": ("H52", "BD64 skin switch wall -> switch overlay on D64 tan panels"),
    "TILE4507": ("SDOORA", "X-braced metal door -> D64 tech door"),
    "TILEDCAC": ("SDOORFA", "chevron metal door -> D64 space door"),
    "TILE55F3": ("SDOORD", "framed metal door -> D64 framed tech door"),
    "TILE55F4": ("SDOORD", "framed metal door -> D64 framed tech door"),
    "TILE55F5": ("SDOORD", "framed metal door -> D64 framed tech door"),
    "TILE37CD": ("CDOR3TA", "demon-face door -> D64 ornate castle door"),
    "TILE3B6E": ("CDOR2TA", "ornate door -> D64 ornate castle door"),
    "TILEC571": ("CBTRAKA", "blue key light strip -> D64 blue key track"),
    "TILE6667": ("CYTRAKA", "yellow key light strip -> D64 yellow key track"),
    "TILED4A9": ("CASL19", "square cross ornament -> D64 cross panel"),
    "TILEE221": ("C302", "demon statue panel -> D64 stone demon face", {"door": "CDOR4BB"}),
    "TILEDC62": ("C2", "dark demon niche -> D64 dark demon face"),
    "TILEB708": ("BLANK", "solid black -> D64 BLANK"),
    "TILEC6E3": ("SEXIT", "EXIT sign -> D64 exit sign"),
    "PC102A": ("SPACEAS", "grey panel with UAC screen -> D64 panel with screen"),
    "SKYBOX6B": ("BLANK", "skybox picture: black on walls, nothing on 2-sided lines (sky shows through)",
                 {"mid2": "-"}),
    "SKYBOX9": ("BLANK", "skybox picture: black on walls, nothing on 2-sided lines", {"mid2": "-"}),
}
BD64_F = {
    "BLANK": ("BLANK", "black flat -> D64 BLANK"),
    "CAUTION1": ("SPACECD", "hazard stripes -> D64 hazard-stripe panel"),
    "FTILE2ED": ("SFLATCH", "round metal plate with blue centre -> D64 round light plate"),
    "FTILE3BF": ("SFLATCH", "round metal plate with blue centre -> D64 round light plate"),
    "CUSTOM56": ("SFLATCH", "round metal plate with blue centre -> D64 round light plate"),
    "CUSTOMCI": ("SLUDGEA", "spotted brown liquid -> D64 sludge"),
    "FTILED81": ("WATERA", "dark blue water -> D64 water"),
    "NEW22": ("CASFL21", "tan flagstones -> D64 grey/tan stone"),
    "NEW55": ("SDFLTC", "studded plate -> D64 bolted plate"),
    "NEW57": ("CASFL57", "dark olive -> D64 olive grass"),
    "NEW61": ("SFLATC", "dark riveted plate -> D64 riveted plate"),
    "NEW72": ("CASFL58", "green -> D64 grass"),
    "NEW84": ("CASF203", "dark X pattern -> D64 X tile"),
    "SPECIAL3": ("CASFL53", "dark green diagonal tiles -> D64 green-grey tiles"),
    "SPECIAL5": ("CASF203", "dark X tile -> D64 X tile"),
    "SPECIALI": ("SFLATDC", "gold hex tiles -> D64 orange hex"),
    "SPECIALJ": ("CASFL56", "dark brown -> D64 brown"),
}


def main():
    t = json.load(open(DST))
    for k, v in W.items():
        e = {"tex": v[0], "why": v[1]}
        if len(v) > 2:
            e.update(v[2])
        t["walls"][k] = e
    for k, v in F.items():
        old = t["flats"].get(k)
        if isinstance(old, dict) and (old.get("liquid") or old.get("sky")):
            continue
        t["flats"][k] = {"tex": v[0], "why": v[1]}
    for k, v in SWITCHES.items():
        t["switches"][k] = {"switch": v[0], "wall": v[1], "why": v[2]}
    # functional flats keep their flags; give them reasons
    for k, v in t["flats"].items():
        if isinstance(v, dict) and (v.get("liquid") or v.get("sky")) and not v.get("why"):
            v["why"] = "sky flat" if v.get("sky") else "%s liquid -> D64 %s" % (v["liquid"], v["tex"])
    import re
    for kind, fam in (("walls", FAMILY_W), ("flats", FAMILY_F)):
        for n, v in list(t[kind].items()):
            if isinstance(v, dict):
                continue
            for rx, tex, why in fam:
                if re.search(rx, n):
                    t[kind][n] = {"tex": tex, "why": "family rule: %s (not used by a converted map yet)" % why}
                    break
    ov = {"_comment": "Hand fixes for Brutal Doom 64 names (applied only with data/bd64_texture_map.json).",
          "walls": {}, "flats": {}}
    for k, v in BD64_W.items():
        e = {"tex": v[0], "why": v[1]}
        if len(v) > 2:
            e.update(v[2])
        ov["walls"][k] = e
    for k, v in BD64_F.items():
        e = {"tex": v[0], "why": v[1]}
        if v[0] in ("SLUDGEA", "WATERA", "SLIMEA", "BLOODA"):
            e["liquid"] = {"SLUDGEA": "sludge", "WATERA": "water", "SLIMEA": "nukage", "BLOODA": "lava"}[v[0]]
        ov["flats"][k] = e
    t["bd64_overrides"] = ov
    t["role_rules"] = ROLE_RULES
    t["_comment"] = ("PC Doom 1/2 texture -> Doom 64 (N64) texture names. Source of truth. Entries with a "
                     "'why' are hand-picked (tools/texmap_hand.py); plain strings are automatic image matches "
                     "(tools/build_texmap.py) for names no converted map uses yet. Per-role keys (step, "
                     "pitedge, pitedge_<liquid>, upper, door, mid2) override the pick in that role. "
                     "'switches': PC switch -> Doom 64 switch overlay (A/B pair) + wall behind it. "
                     "'role_rules': context rules (see README 'Textures'). Names only, no game data.")
    json.dump(t, open(DST, "w"), indent=1)
    print("hand walls %d flats %d switches %d" % (len(W), len(F), len(SWITCHES)))


if __name__ == "__main__":
    main()
