"""Make-BytePatches-202.py - 2.0.2 "Team Racing" byte-patch table (developer tool).

Same engine as Make-BytePatches.py but the 2.0.2 file set. Compares the OEM files
from the extracted 2.0.2 disc with the patched copies in a working 2.0.2 install and
writes Patches\\nascar-202-bytepatches.txt. Only same-size patches (verify-then-overwrite,
no Python on the player's PC).

NASCAR_Selection.am carries only the Kevin Harvick edit here. Its MusicDir absolute path
depends on the install location and must be applied separately (after these patches; the
patch check only looks at its own offsets). The dongle image and the mode-limit are done
at runtime by the shim.

Kevin Harvick: the 2.0.2 disc removes him as a playable driver in three scene one-offs
(driver select skips him, the Drivers operator page shows him as "Disable" and refuses
changes, the attract high-score screen shows car 29 as number 100). All three are removed;
the operator Drivers page is the switch (DriversDisabled bit 8 = original arcade).

The working install is one WITHOUT the lobby edits: they are applied here, in memory. --no-lobby leaves them out.

Usage: python -I Make-BytePatches-202.py <payload File_Group> <working install> <out file> [folder for patched copies]
"""
import os
import sys

FILES = [
    r"Shell\bin\plugins\NASCARPlugIn.dll",   # timezone S->G, CD check D:->?:, operator Receive(0), WAN off, nightly-restart check off
    r"Shell\bin\Dongle.dll",                 # image NASCAR2.0CTRYXX_CAB0 (fixed, same-size)
    r"Shell\bin\plugins\HerculesPlugIn.dll", # coin-monitor wait (if patched)
    r"Shell\Shell.am",                       # nvcpl Gvr.Launch mode 0 -> 2 (x2); 15 s IO-board wait -> 0.5 s
    r"Shell\NASCAR_Attract.am",              # CabinetComm receivedPacket && guard; high scores show car 29 (not 100)
    r"Shell\NASCAR_Selection.am",            # driver select no longer skips Kevin Harvick
    r"Shell\OPERATOR_MENUS\Operator.am",     # Drivers page: Kevin Harvick no longer forced to "Disable"
]
MERGE_GAP = 8

# The arcade lobby ([Multiplayer] Mode=lobby), added here on top of the working install's files. As in 1.5 only the scene
# from driver select to the lobby sends to the other cabinets. This disc shows the players' names by itself; PlayerName
# means "logged in" in its menus, so the lobby name is LobbyName (NascarLaunch.exe).
SELECTION_LINK = [
    (b"this.LobbyTimerShort = 5;", b"this.LobbyTimerShort = 15;"),              # time for players who just pressed Start
    (b"""	this.maxLinkId = Gvr""", b"""	if ( !this.lobbyTimerAdjustment ) this.lobbyTimerAdjustment = 0;
	this.maxLinkId = Gvr"""),
    (b"""	sendString += "PN:" + playerInfo.name + "|";""", b"""	if ( typeof gvrPN == "undefined" ) { gvrPN = "" + Gvr.Call("RegRead", RegPath, "LobbyName"); if ( gvrPN == "undefined" || gvrPN == "null" ) gvrPN = ""; }
	sendString += "PN:" + ( playerInfo.name || gvrPN ) + "|";"""),
    (b"""function onUpdate()
{
""", b"""function onUpdate()
{
	if ( Gvr.OnLine ) this.CabinetNumber = Gvr.CabNumber;
"""),
    # the lobby of this disc has no resetCabinetStatus
    (b"scene.Lobby.resetCabinetStatus( this.Cabinets_CabinetNumber[i] - 1 );",
     b"if ( typeof gvrLobby == \"object\" ) gvrLobby.gvrLeft( this.Cabinets_CabinetNumber[i] - 1 );"),
]
LOBBY_PAGE = [
    (b"""	scene.CabinetComm.ShellStatus = "Lobby";
""", b"""	scene.CabinetComm.ShellStatus = "Lobby";
	gvrLobby = this;
"""),
    (b"""			ro.PlayerName.textString	= "Driver " + (i + 1);
""", b"""			ro.active = true;
			ro.PlayerName.textString	= "Driver " + (i + 1);
"""),
    (b"""function onExit()
""", b"""function gvrLeft( n )
{
	if ( this.cabs[n] ) this.cabs[n].status = cabStatus.CS_UNAVAILABLE;
}
function onExit()
"""),
    (b"""		switch (scene.CabinetComm.Cabinets_Status[i])
""", b"""		if ( !this.cabs[cIndex] ) continue;
		switch (scene.CabinetComm.Cabinets_Status[i])
"""),
    # still choosing a team or a track: joining as well
    (b"""			case "DriverSelect" :""", b"""			case "TeamSelect" :
			case "TrackSelect" :
			case "DriverSelect" :"""),
    # a player with a higher number than the places on screen: lay them out again
    (b"""	if (!this.lobbyDone)
	{
""", b"""	if (!this.lobbyDone)
	{
		if ( scene.CabinetComm.NumberOfCabinets() > this.numCabs ) this.onInitialize();
"""),
]
# scenes that would send version and link numbers to strangers
SILENT = [r"Shell\Shell.am", r"Shell\NASCAR_Attract.am"] + [r"Shell\OPERATOR_MENUS\%s.am" % p for p in (
    "Adjust_Gamma", "Adjust_Resolution", "Adjust_Vibrance", "CabinetRestore", "CancelInstantOnline", "CardReader_Test",
    "CommDiagnostic", "Control_Test", "ForceConnect", "Histogram_Continue", "Histogram_GameTime", "InstantOnline",
    "Monitor_Test", "Motion_Test", "Motion_Test_Jesler", "Operator", "SetLinkId", "SetLinkIdAttract", "SetTimeZone",
    "Speaker_Test", "TestConnection", "Unregister", "VersionMismatch")]


def lobby_edits(rel, m15):
    out = []
    if rel in SILENT:
        out.append((b'BEHAVIOR NAME="CabinetComm"', [m15.NOSEND]))
    if rel == r"Shell\NASCAR_Attract.am":
        foot = [(a, b.replace(b'"PlayerName"', b'"LobbyName"')) for a, b in m15.FOOTER]
        out.append((b'BEHAVIOR NAME="CoinDisplay"', foot))
    if rel == r"Shell\NASCAR_Selection.am":
        out += [(b'BEHAVIOR NAME="CabinetComm"', SELECTION_LINK), (b'BEHAVIOR NAME="Behavior3972"', LOBBY_PAGE)]
    return out


def find(root, rel):
    cur = root
    for part in rel.split("\\"):
        hit = [e for e in os.listdir(cur) if e.lower() == part.lower()]
        if not hit:
            raise FileNotFoundError(os.path.join(cur, part))
        cur = os.path.join(cur, hit[0])
    return cur


def runs(a, b):
    out, i, n = [], 0, len(a)
    while i < n:
        if a[i] != b[i]:
            s = i
            while i < n and a[i] != b[i]:
                i += 1
            if out and s - out[-1][1] <= MERGE_GAP:
                out[-1][1] = i
            else:
                out.append([s, i])
        else:
            i += 1
    return out


def main():
    import importlib.util
    args = [a for a in sys.argv[1:] if a != "--no-lobby"]
    lobby = "--no-lobby" not in sys.argv
    payload, install, out = args[:3]
    copies = args[3] if len(args) > 3 else None
    m15 = None
    if lobby:
        spec = importlib.util.spec_from_file_location("m15", os.path.join(os.path.dirname(os.path.abspath(__file__)), "Make-BytePatches-15.py"))
        m15 = importlib.util.module_from_spec(spec); spec.loader.exec_module(m15)
    lines = ["# NASCAR Team Racing 2.0.2 byte patches - generated by Tools\\Make-BytePatches-202.py, do not edit.",
             "# file <install-relative path> / <hex offset> <OEM hex> <patched hex>"]
    for rel in FILES + ([r for r in SILENT if r not in FILES] if lobby else []):
        try:
            oem = open(find(os.path.join(payload, "NASCAR"), rel), "rb").read()
            new = open(find(install, rel), "rb").read() if rel in FILES else oem
        except FileNotFoundError as e:
            sys.exit("missing: " + str(e))
        if len(oem) != len(new):
            sys.exit("size differs, not a byte patch: " + rel)
        if lobby and lobby_edits(rel, m15):
            new = bytearray(new)
            for marker, edits in lobby_edits(rel, m15):
                m15.edit_scene(new, marker, edits)
            new = bytes(new)
        if copies:
            p = os.path.join(copies, rel.replace("\\", os.sep)); os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "wb").write(new)
        r = runs(oem, new)
        lines.append("file " + rel)
        for s, e in r:
            lines.append("%x %s %s" % (s, oem[s:e].hex(), new[s:e].hex()))
        print("%-45s %3d patch(es), %6d bytes" % (rel, len(r), sum(e - s for s, e in r)))
    with open(out, "w", newline="\r\n") as f:
        f.write("\n".join(lines) + "\n")
    print("-> " + out)


if __name__ == "__main__":
    main()
