r"""Make-BytePatches-15.py - byte-patch table for the 1.5 disc (developer tool).

Applies every edit below to the files of the extracted 1.5 disc, in memory, and writes
Patches\nascar-15-bytepatches.txt. The installer checks the original bytes before it writes, and
no file changes size: an edited script keeps its compressed length.

Usage: python -I Make-BytePatches-15.py <disc payload File_Group> <out file> [folder for patched copies]
"""
import importlib.util, os, re, struct, sys, zlib

HERE = os.path.dirname(os.path.abspath(__file__))


def tool(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(HERE, name + ".py"))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
    return m


deflate_exact = tool("Patch-AmPaths").deflate_exact
dongle = tool("Patch-DongleDll")
b2 = tool("Make-BytePatches-202")

# Programs: (offset, original, patched, what for)
PLUGINS = {
    r"Shell\bin\plugins\NASCARPlugIn.dll": [
        (0xE300, "558bec", "31c0c3"),        # nightly restart check: "not yet"
        (0x3342C, "8b4c2408", "33c99090"),   # operator menu: no 1 s receive timeout
        (0x3FD50, "44", "3f"),               # drive D: is not the coin PC's CD drive
        (0x96E92, "53", "47"),               # SetTimeZoneInformation -> Get: the PC keeps its time zone
    ],
    r"Shell\bin\plugins\HerculesPlugIn.dll": [
        (0x4904, "8b450c", "33c090"),        # no wait for the cabinet's monitor programs
    ],
}

# The cabinet link plug-in is not loaded, so Gvr.Packet is undefined there.
GUARD = (b"while ( receivedPacket.length > 0 )", b"while ( receivedPacket && receivedPacket.length > 0 )")
NVCPL = re.compile(rb'(Gvr\.Launch\( "rundll32 nvcpl\.dll[^;\n]*, "", )0( \);)')
# The 12 race cars without a place in driver select (ExtraDriver1.. in nascar_registry.ini, written by
# GvrDriverArt.exe). They get the numbers 18 and up; 17 is the unused career entry. The scene has 18 cards
# and shows at most 13, so the cards take turns: card (gvrPos + k) mod 18 shows the driver k places from the
# middle. The large picture of an added driver uses the career entry's spare one.
# Pictures load in the background, and a card given a second picture while the first still loads keeps the
# first. So the disc's own loading is taken out and gvrBind gives every card its picture once. The shared large
# picture waits half a second between two drivers, hidden meanwhile.
EXTRA_LOAD = b"""	try { this.gvrExtra(); } catch (x) { output("GVR extra drivers failed: " + x); }
		// Make sure we don't overextend the number of available drivers
		this.center			= centerDriver % this.driverList.length;
		this.gvrBind();
"""
EXTRA_FUNCS = rb"""
function gvrExtra()
{
	this.gvrCards = 0; this.gvrOnce = 0;
	var on = "" + Gvr.Call("RegRead", RegPath, "ExtraDrivers");
	if (on == "0" || on == "false") return;
	var add = new Array(), has = ",", cards = this.parent.groups;
	for (var a = 0; a < this.driverList.length; a++) has += this.driverList[a].index + ",";
	for (var i = 12; i < 17; i++) if (has.indexOf("," + i + ",") < 0) add[add.length] = i;
	for (var n = 1; n < 41; n++)
	{
		var e = "" + Gvr.Call("RegRead", RegPath, "ExtraDriver" + n);
		if (e.length < 5 || e == "undefined" || e == "null") break;
		var f = e.split(";"), c = f[2].split(",");
		i = 17 + n;
		if (f.length < 4 || c.length != 3) continue;
		carNum[i] = f[0];
		driverFaceTex[i] = "Faces\\" + f[1] + ".png";
		driverNameTex[i] = "Names\\" + f[1] + ".png";
		driverNumTex[i] = "Numbers\\" + f[1] + ".png";
		driverCarSkin[i] = "Cars\\" + f[1] + ".jpg";
		driverInfo[i] = f[3].split("/").join("\n");
		for (var k = 0; k < 3; k++) driverMatColor[i * 3 + k] = Number(c[k]);
		add[add.length] = i;
	}
	if (this.driverList.length + add.length < 13) return;
	this.gvrPos = 0; this.gvrShown = new Array();
	for (a = 0; a < add.length; a++) this.driverList[this.driverList.length] = new driverData(add[a], cards[0]);
	this.gvrCards = cards;
	output("GVR extra drivers: " + add.length);
}
function gvrBind()
{
	var n = this.driverList.length;
	if (!this.gvrCards)
	{
		if (this.gvrOnce) return;
		this.gvrOnce = 1;
		for (var j = 0; j < n; j++)
		{
			this.gvrTex(this.driverList[j].renderObject.Picture, driverFaceTex[this.driverList[j].index]);
			this.gvrTex(this.driverList[j].renderObject.Number, driverNumTex[this.driverList[j].index]);
		}
		return;
	}
	for (var k = -6; k < 7; k++)
	{
		var d = this.driverList[(this.center + k + n) % n], c = (this.gvrPos + k + 18) % 18, o = this.gvrCards[c];
		d.renderObject = o;
		if (this.gvrShown[c] == d.index) continue;
		this.gvrShown[c] = d.index;
		this.gvrTex(o.Picture, driverFaceTex[d.index]);
		this.gvrTex(o.Number, driverNumTex[d.index]);
	}
}
function gvrTex(node, file)
{
	var m = node.Material604.maps[0];
	m.frozen = false; m.remoteSource = this.texFolder + "\\Textures\\" + file; m.frozen = true;
}

"""
DRIVER_SELECT = [
    (re.compile(rb"\t\t\t\tvar faceTex\t.*?numTex\[0\]\.frozen\t\t= true;\n", re.S), b""),
    (b"""		// Make sure we don't overextend the number of available drivers
		this.center			= centerDriver % this.driverList.length;
""", EXTRA_LOAD),
    (b"""function deactivateAllDrivers(deactivateUnused)
""", EXTRA_FUNCS + b"""function deactivateAllDrivers(deactivateUnused)
"""),
    (b"""			// Deactivate the nodes and start over
""", b"""			this.gvrPos = (this.gvrPos + (this.animRate > 0 ? 17 : 1)) % 18;
			this.gvrBind();
"""),
]
DRIVER_NAMES = [
    (b"bigHeadIndex < driverNameTex.length", b"bigHeadIndex < 18"),
    (b"""	// Set and activate the bighead
""", rb"""	var big = index;
	this.gvrWant = 0;
	if (index > 17)
	{
		this.gvrWant = index;
		big = this.gvrBig() ? 17 : -1;
	}
"""),
    (b"""function onSlideOut()
""", rb"""function gvrBig()
{
	if (this.gvrHave == this.gvrWant) return true;
	if (presentation.realTime < this.gvrNext) return false;
	var g = this.parent.BigHeads.groups[17], t = [g.Picture.Material604.Texture, g.Number.Material604.Texture];
	for (var q = 0; q < 2; q++)
	{
		t[q].frozen = false;
		t[q].remoteSource = this.texFolder + "\\Textures\\" + (q ? driverNumTex : driverFaceTex)[this.gvrWant];
		t[q].frozen = true;
	}
	this.gvrHave = this.gvrWant;
	this.gvrNext = presentation.realTime + 0.5;
	g.position.x = -180.0;
	g.Number.position.x = -170.0;
	return true;
}
function onSlideOut()
"""),
    (b"""	if ( this.frameCounter > 7 )
	{		
""", b"""	if ( this.frameCounter > 7 )
	{		
		if (this.gvrWant) this.gvrBig();
"""),
    (b"if ( bigHeadIndex == index )", b"if ( bigHeadIndex == big )"),
]
# The arcade lobby ([Multiplayer] Mode=lobby). Only driver select to lobby sends to the other cabinets: the other
# scenes would compare versions and link numbers with strangers and show their mismatch pages.
SEND = re.compile(rb'Gvr\.Call\( "SendPacket", this\.[sS]endString \);')
NOSEND = (SEND, b";")
LOBBY_LINK = [
    (b"this.LobbyTimerShort = 5;", b"this.LobbyTimerShort = 15;"),              # time for players who just pressed Start
    (b"""	this.maxLinkId = Gvr""", b"""	if ( !this.lobbyTimerAdjustment ) this.lobbyTimerAdjustment = 0;
	this.maxLinkId = Gvr"""),
    (b"""	sendString += "PN:" + playerInfo.name + "|";""", b"""	if ( typeof gvrPN == "undefined" ) { gvrPN = "" + Gvr.Call("RegRead", RegPath, "PlayerName"); if ( gvrPN == "undefined" || gvrPN == "null" ) gvrPN = ""; }
	sendString += "PN:" + gvrPN + "|";"""),
    (b"""	Gvr.Call( "SendPacket", sendString );""", b"""	if ( Gvr.OnLine ) Gvr.Call( "SendPacket", sendString );"""),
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
	if ( this.gvrLogoY == undefined ) this.gvrLogoY = Scene.Master.Logo.position.y;
"""),
    (b"= Scene.Master.Logo.position.y * (", b"= this.gvrLogoY * ("),
    (b"""			ro.PlayerName.textString	= "Driver " + (i + 1);
""", b"""			ro.active = true;
			ro.PlayerName.textString	= "Driver " + (i + 1);
"""),
    (b"""function onExit()
""", b"""function gvrLeft( n )
{
	if ( this.cabs[n] ) this.cabs[n].status = cabStatus.CS_UNAVAILABLE;
}
function gvrCar( d )
{
	if ( d < 18 ) return carTex[d];
	return "LobbyCar" + ( "" + Gvr.Call("RegRead", RegPath, "ExtraDriver" + (d - 17)) ).split(";")[0] + ".png";
}
function onExit()
"""),
    (b"""		switch (scene.CabinetComm.Cabinets_Status[i])
""", b"""		if ( !this.cabs[cIndex] ) continue;
		var pn = "" + scene.CabinetComm.Cabinets_PlayerInfo[i].name;
		if ( !pn.length || pn == "undefined" ) pn = "Driver " + (cIndex + 1);
		if ( this.cabs[cIndex].pn != pn ) { this.cabs[cIndex].pn = pn; this.cabs[cIndex].renderObj.PlayerName.textString = pn; }
		switch (scene.CabinetComm.Cabinets_Status[i])
"""),
    (b"carTex[this.cabs[i].driver];", b"this.gvrCar(this.cabs[i].driver);"),
    # a player with a higher number than the places on screen: lay them out again
    (b"""	if (!this.lobbyDone)
	{
""", b"""	if (!this.lobbyDone)
	{
		if ( scene.CabinetComm.NumberOfCabinets() > this.numCabs ) this.onInitialize();
"""),
]
FOOTER = [(b"""textString = "PLAYER " + scene.CabinetComm.CabinetNumber;""",
           b"""textString = this.gvrFooter();"""),
          (b"""function updateDriver()
""", b"""function gvrFooter()
{
	if ( this.gvrN == undefined ) { this.gvrN = "" + Gvr.Call("RegRead", RegPath, "PlayerName"); if ( this.gvrN == "undefined" || this.gvrN == "null" ) this.gvrN = ""; }
	return "DRIVER " + ( this.gvrN.length ? this.gvrN.toUpperCase() : Gvr.CabNumber ) + "     " + Gvr.NumCabinetsOnLine + " ONLINE";
}
function updateDriver()
""")]
SCENES = {
    r"Shell\Shell.am": [
        (b'BEHAVIOR NAME="Behavior95"', [
            (NVCPL, rb"\g<1>2\g<2>"),                                              # mode 0 stops the menus until it ends
            (b"presentation.realTime + 38.0", b"presentation.realTime + 0.5"),      # wait for the I/O board
            (b"presentation.realTime + 7.0", b"presentation.realTime + 0.5"),       # wait for the monitor
        ]),
        (b'BEHAVIOR NAME="CabinetComm"', [GUARD, NOSEND]),
    ],
    # Mode 0 pauses the menus as for a race, and they never came back from these two pages.
    r"Shell\OPERATOR_MENUS\Operator.am": [(b'BEHAVIOR NAME="Behavior2508"', [(NVCPL, rb"\g<1>2\g<2>")]),
                                               (b'BEHAVIOR NAME="CabinetComm"', [NOSEND])],
    r"Shell\OPERATOR_MENUS\Adjust_Resolution.am": [
        (b'BEHAVIOR NAME="Behavior249"', [(NVCPL, rb"\g<1>2\g<2>")]),
        (b'BEHAVIOR NAME="Behavior82"', [(NVCPL, rb"\g<1>2\g<2>")]),
        (b'BEHAVIOR NAME="CabinetComm"', [NOSEND]),
    ],
    r"Shell\NASCAR_Attract.am": [(b'BEHAVIOR NAME="CabinetComm"', [GUARD, NOSEND]), (b'BEHAVIOR NAME="CoinDisplay"', FOOTER)],
    r"Shell\NASCAR_Selection.am": [
        (b'BEHAVIOR NAME="CabinetComm"', [GUARD] + LOBBY_LINK),
        (b'BEHAVIOR NAME="Behavior3972"', LOBBY_PAGE),
        (b'BEHAVIOR NAME="DriverSelect_Behavior"', DRIVER_SELECT),
        (b'BEHAVIOR NAME="Behavior3721"', DRIVER_NAMES),
        (b'BEHAVIOR NAME="CarSkin_Behavior"', [(b"index < driverType.D_MAX", b"driverCarSkin[index]")]),
    ],
}
for _page in ("Adjust_Gamma", "Adjust_Vibrance", "CardReader_Test", "CommDiagnostic", "Control_Test", "Histogram_Continue",
              "Histogram_GameTime", "Monitor_Test", "Motion_Test", "Operator New", "SetLinkId", "SetLinkIdAttract",
              "Speaker_Test", "VersionMismatch"):
    SCENES[r"Shell\OPERATOR_MENUS\%s.am" % _page] = [(b'BEHAVIOR NAME="CabinetComm"', [NOSEND])]


def edit_scene(data, marker, edits):
    for m in list(re.finditer(rb"ANRK\x00\x00\x00\x00", bytes(data))):
        a = m.start(); s = a + 12
        tag, rec_len = struct.unpack_from("<HI", data, a - 10)
        unc = struct.unpack_from("<I", data, a + 8)[0]
        if tag != 0x1770 or rec_len != unc + 22:
            continue
        o = zlib.decompressobj(); text = o.decompress(bytes(data[s:]))
        clen = len(data) - s - len(o.unused_data)
        if marker not in text:
            continue
        crlf = b"\r\n" in text
        t = text.replace(b"\r\n", b"\n")
        for find, repl in edits:
            if isinstance(find, bytes):
                n = t.count(find); t = t.replace(find, repl)
            else:
                t, n = find.subn(repl, t)
            if not n:
                sys.exit("not found in %s: %s" % (marker, find))
            print("    %s: %d x %s" % (marker.decode(), n, (find if isinstance(find, bytes) else find.pattern)[:50].decode()))
        # full-line comments go, to make room
        t = b"\n".join(l for l in t.split(b"\n") if not l.lstrip().startswith(b"//"))
        for tight in (False, True):             # then blank lines, indents and trailing comments, when it must
            if tight:
                t = b"\n".join(l for l in (re.sub(rb";\s*//[^\"']*$", b";", l).strip() for l in t.split(b"\n")) if l)
            new = t.replace(b"\n", b"\r\n") if crlf else t
            stream = deflate_exact(new, bytes(data[s:s + 2]), clen)
            if stream is not None: break
        if stream is None:
            sys.exit("%s does not fit" % marker)
        assert zlib.decompress(stream) == new
        data[s:s + clen] = stream
        struct.pack_into("<I", data, a + 8, len(new)); struct.pack_into("<I", data, a - 8, len(new) + 22)
        return
    sys.exit("record not found: %s" % marker)


def main():
    import pefile
    payload, out = sys.argv[1:3]
    copies = sys.argv[3] if len(sys.argv) > 3 else None
    root = os.path.join(payload, "NASCAR")
    lines = ["# NASCAR 1.5 disc byte patches - generated by Tools\\Make-BytePatches-15.py, do not edit.",
             "# file <install-relative path> / <hex offset> <OEM hex> <patched hex>"]
    for rel in list(PLUGINS) + [r"Shell\bin\Dongle.dll"] + list(SCENES):
        oem = open(b2.find(root, rel), "rb").read(); new = bytearray(oem)
        for off, a, b in PLUGINS.get(rel, []):
            a, b = bytes.fromhex(a), bytes.fromhex(b)
            if oem[off:off + len(a)] != a: sys.exit("%s: other bytes at %x" % (rel, off))
            new[off:off + len(b)] = b
        if rel.endswith("Dongle.dll"):
            pe = pefile.PE(data=oem); off = pe.get_offset_from_rva(dongle.FILLER_RVA)
            if oem[off:off + 16] != dongle.FILLER_SIG: sys.exit("Dongle.dll: other build")
            stub = dongle.build_stub(dongle.build_record(b"NASCAR1.5CTRYXX_CAB0"))
            new[off:off + len(stub)] = stub
            dongle.neutralise_relocs(new, pe, dongle.FILLER_RVA, dongle.FILLER_RVA + len(stub))
        for marker, edits in SCENES.get(rel, []):
            edit_scene(new, marker, edits)
        assert len(new) == len(oem)
        r = b2.runs(oem, new)
        lines.append("file " + rel)
        lines += ["%x %s %s" % (s, oem[s:e].hex(), bytes(new[s:e]).hex()) for s, e in r]
        print("%-42s %3d patch(es), %6d bytes" % (rel, len(r), sum(e - s for s, e in r)))
        if copies:
            p = os.path.join(copies, rel.replace("\\", os.sep)); os.makedirs(os.path.dirname(p), exist_ok=True)
            open(p, "wb").write(new)
    with open(out, "w", newline="\r\n") as f:
        f.write("\n".join(lines) + "\n")
    print("-> " + out)


if __name__ == "__main__":
    main()
