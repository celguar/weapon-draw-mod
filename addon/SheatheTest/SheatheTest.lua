-- sheathe test: the in-game readout and controls for sheathe.dll.
--
-- A 1.12 addon has one way to talk to a .dll: the CVar. sheathe.dll registers
-- its own CVars (sheatheLoaded, sheatheAnim, sheatheUnits, sheatheStats,
-- sheatheNote) with the client's own Register at 0x63db90 about a second after
-- the client's Lua comes up, so this file can ask whether the mod is there at
-- all: GetCVar of a name the client never registered raises a Lua error, which
-- is what HasCVar below catches, and it is what makes the game's Defaults
-- button answer with the mod's own values. The other half of this contract is
-- the header of the in-game control channel in src/mod.c.
--
-- One limit decides how to read everything here: the mod has no per-frame hook.
-- It hooks the sheathe machinery, so it reads its controls at the moment a
-- sheathe change happens. Every control below takes effect at the NEXT such
-- change; a crowded city answers in milliseconds and a lone stand answers
-- never, which is the same fact the log's "the landings ran N times" line
-- carries. /sheathe watch is how you watch one happen.

local function Say(text)
	DEFAULT_CHAT_FRAME:AddMessage("|cff88cc88sheathe|r: " .. text);
end

-- pcall, because GetCVar of a CVar that was never registered is an error.
local function HasCVar(name)
	local ok, value = pcall(GetCVar, name);
	return ok and value ~= nil;
end

local function Get(name)
	local ok, value = pcall(GetCVar, name);
	if not ok then
		return nil;
	end
	return value or "";
end

-- The two channels the DLL writes inside the client's own string, so they have
-- to still be exactly this wide: CVAR_STATS_BYTES and CVAR_NOTE_BYTES in src/mod.c.
-- The client saves a CVar to Config.wtf once it differs from the default it was
-- registered with, and reads a saved one back trimmed, so from the second login
-- on these come back short and the DLL refuses to write in place. Padding them
-- back here is what gives the DLL somewhere to write again: the value that was
-- in them is lost, and the DLL's next poll writes the newest one.
local STATS_LEN = 400;
local NOTE_LEN = 200;

local function Channel(name, len)
	local raw = Get(name);
	if raw == nil then
		return nil;
	end
	if string.len(raw) ~= len then
		if raw ~= "" then
			Say("the " .. name .. " CVar came back " .. string.len(raw) .. " characters long, not the " .. len .. " it was registered with:");
			Say("the client saved it trimmed. It is padded back here, and the mod writes its current line into it at its next poll.");
		end
		-- the padding is what the DLL's width check looks for
		SetCVar(name, string.rep(" ", len));
		return nil;
	end
	return raw;
end

-- ---- what the DLL writes in sheatheStats --------------------------------------------------
--
-- One padded line of name=value; pairs, rewritten at every poll:
--   mode=a;hooks=wct1t2t3t4t5o1o2o3o4o5;anim=1;units=player kinds, any class, no
--   cap, both directions, any health;visits=17;refused=0,0,0,0,0;different=9;
--   flags=t1t4;lua=1;page=31c0000;controls=1
-- mode is the rung, hooks which sites installed as their letters -- w the watcher
-- of the server's sheathe byte, c the animation reconcile's fallback, t1..t5 the
-- reconcile's five forced-state sites, which the requested animation's weapon
-- flags drive, and o1..o5 the five the client's play makes, an attack start, an
-- attacker-state message and three spell places; the install line names each
-- letter again beside the site's address, so a log and this line agree. anim
-- whether the flag is allowed to change now, units the whole selection the gates
-- are using, including which directions of the change are let through and
-- whether a unit at or below 0 health is skipped, visits how many times a
-- landing ran, refused how many of those the kind gate, the class list, the
-- unit cap, the direction gate and the dead-unit gate each said no to in that
-- order, different how many distinct units were given the animation, flags the
-- sites whose resumed calls were last handed the animation rather than the
-- stock at-once change, in the same letters, and a dash when none of them was:
-- a site that has not been visited since the install is still at the stock 1, so
-- it is not in the list, which is what makes this figure answer "what is
-- animated right now" rather than "what was decided at some point". lua
-- whether the client's Lua was up when the CVars were registered, page the
-- landing page the install named, and controls 1 when the mod registered its
-- controls and 0 when the mode file's q asked for none, which is the figure that
-- says whether a run even had a way to be told anything.

local function StatsParse(raw)
	local v = {};
	for k, val in string.gfind(raw, "([^;=]+)=([^;]*)") do
		v[k] = val;
	end
	return v;
end

-- The padding is trimmed before the emptiness test, because a channel that is
-- only padding has nothing in it and an empty parse would read as question marks.
local function StatsRead()
	local raw = Channel("sheatheStats", STATS_LEN);
	if raw == nil then
		return nil;
	end
	raw = string.gsub(raw, "%s+$", "");
	if raw == "" then
		return nil;
	end
	return StatsParse(raw);
end

local function G(v, k)
	if v and v[k] then
		return v[k];
	end
	return "?";
end

-- One chat line with everything, in the order a report reads it.
local function StatsSay()
	if not HasCVar("sheatheStats") then
		Say("no sheatheStats CVar: the mod is not loaded, or its CVar functions are not where this WoW.exe keeps them,");
		Say("which the log names. The mode file is then the whole setting.");
		return;
	end
	local v = StatsRead();
	if not v then
		Say("the stats line has not been written yet: the mod reads its controls at a sheathe change, so make one happen");
		Say("(change gear, start an attack, let a remote player sheathe) and ask again.");
		return;
	end
	-- one line each in the chat frame, so the readout is in three
	Say("mode " .. G(v, "mode") .. ", hooks " .. G(v, "hooks") .. ", anim " .. G(v, "anim") .. ", units " .. G(v, "units") .. ".");
	Say("landings ran " .. G(v, "visits") .. ", refused kind/class/cap/direction/dead " .. G(v, "refused") .. ", different units " .. G(v, "different") .. ".");
	Say("the sites whose resumed calls were last handed the animation, in the same letters as hooks, are " .. G(v, "flags") .. " (a dash is none, and a site never visited since the install is not in the list).");
	Say("controls " .. G(v, "controls") .. " (1 is the in-game controls exist, 0 the mode file asked for none).");
end

-- ---- the two controls ----------------------------------------------------------------------

local function AnimSet(on)
	if not HasCVar("sheatheAnim") then
		Say("no sheatheAnim control: the mod is not loaded or its control channel refused, so only the mode file sets this run.");
		return;
	end
	SetCVar("sheatheAnim", on and "1" or "0");
	-- the two arms print a different middle, so the answer is built in two
	-- lines: the frame keeps one line per AddMessage
	Say("sheatheAnim is " .. (on and "1: the flag changes and the client's own animation path runs" or "0: the stock at-once change is kept"));
	Say("It takes effect at the next sheathe change, and the log and the flags figure both answer whether it did.");
end

-- ---- the grammar record, and the string it stands for ---------------------------------

-- The window is not a second setting. The two questions it asks -- which way the
-- weapons go, and whether a unit at 0 health counts -- are letters of the same
-- grammar the mode file and the sheatheUnits control already carry, so the window
-- only has to turn buttons into that string. What that means for keeping the
-- whole grammar: everything the grammar can say is remembered in one record, in
-- grammar fragments, and every change re-sends the whole string, so changing the
-- direction cannot quietly drop a class list or a cap typed by hand through
-- /sheathe units -- GrammarParse fills the same record from whatever string was
-- last sent, which is what keeps the panel from rewriting a selection made
-- outside it.

local sel = { kind = "", dir = "", alive = "", classes = "", cap = "", verbose = "" };

-- The letters of the in-game grammar, one record per letter. x and # keep their
-- whole fragment (the marker and its digits or ids), which is why an x the user
-- sent by hand survives a later click on a direction button.
local function GrammarParse(text)
	local i = 1;
	local n = string.len(text or "");
	local c;
	while i <= n do
		c = string.sub(text, i, i);
		if c == "p" or c == "k" then
			sel.kind = c;
		elseif c == "d" or c == "z" then
			sel.dir = c;
		elseif c == "h" then
			sel.alive = "h";
		elseif c == "v" then
			sel.verbose = "v";
		elseif c == "x" or c == "#" then
			-- the marker and everything that belongs to it: the DLL wants the
			-- digits straight after an x and an id list straight after a #, so
			-- the fragment is kept whole rather than re-built from its parts
			local j = i + 1;
			while j <= n do
				local c2 = string.sub(text, j, j);
				if c2 == "," or (c2 >= "0" and c2 <= "9") then
					j = j + 1;
				else
					break;
				end
			end
			if j > i + 1 then
				local frag = c .. string.sub(text, i + 1, j - 1);
				if c == "x" then
					sel.cap = frag;
				else
					sel.classes = frag;
				end
			end
			i = j - 1;
		end
		i = i + 1;
	end
end

-- the whole grammar the selection stands for, in the order the DLL reads it
local function GrammarBuild()
	return sel.kind .. sel.dir .. sel.alive .. sel.classes .. sel.cap .. sel.verbose;
end

-- sheatheUnits carries the mode file's own grammar, so the letters mean the same
-- thing here as they do in sheathe-mod.mode: p every kind, k only the units whose
-- player bit is clear, #1,8,11 class ids (1 warrior, 2 hunter, 3 paladin, 4 rogue,
-- 5 priest, 7 shaman, 8 mage, 9 warlock, 11 druid), x40 the cap on distinct units,
-- v the log's per-change lines, and the two that answer when the animation should
-- work: d only the direction that takes the weapons out of a sheath -- the state
-- the site hands the setter is 1 melee or 2 ranged -- z only the direction that
-- puts them back, the state 0, and h a unit whose UNIT_FIELD_HEALTH is at or below
-- 0 is skipped, the same word the client's manual toggle tests at 0x5eb502 before
-- it lets a toggle through. Empty means "back to what the mode file asked for".
-- The rung and which site gets hooked are NOT in here: which site is hooked is a
-- decision the install made once, and nothing later can unhook a site. q, the mode
-- file's "no in-game controls at all", is not in here either: the letter turns off
-- the client CVar calls, and this control is one of them, so a q that came through
-- here would switch off its own carrier. The mod logs it as an unknown letter and
-- leaves the selection alone.
local function UnitsSet(text)
	if not HasCVar("sheatheUnits") then
		Say("no sheatheUnits control: the mod is not loaded or its control channel refused, so the mode file's selection is the whole selection.");
		return;
	end
	if text == "" then
		-- the DLL reads an empty control as the mode file's own snapshot
		SetCVar("sheatheUnits", "");
		Say("units are back to what the mode file asked for; the units figure in the stats line names what is in use now.");
		return;
	end
	-- the record is filled from what was sent, so a change made through the window
	-- or through /sheathe when later carries the letters typed here instead of
	-- overwriting them
	GrammarParse(text);
	SetCVar("sheatheUnits", text);
	Say("units are now " .. text .. ". The mod parses it at the next sheathe change; a letter it does not know is logged and skipped.");
	Say("The units figure in the stats line is what answers what took effect.");
end

-- ---- the sender and the window for WHEN the animation should work ----------------------

-- The sender has to come after the control it sends, and the window after the
-- sender, which is why this part sits here rather than beside the record above:
-- in this language a local name is only visible below the line that declares it.

-- a change from any of the three doors -- the window's buttons, the slash
-- command, a hand-typed grammar -- goes through here, so the record and the
-- CVar can never disagree and a change to one letter always carries the rest
local function WhenApply(why)
	UnitsSet(GrammarBuild());
	if why then
		Say(why);
	end
end

-- ---- the when window ---------------------------------------------------------------------

-- Two questions, in the order a player asks them: which way the weapons go,
-- and whether a unit that is dying counts. Both are answered by letters, so
-- the window is only a way of saying the grammar with buttons; the line at
-- the bottom prints the string that was sent and what the DLL's own units
-- figure says is in use, which is the pair that answers whether the next
-- sheathe change took it.

local WHEN_DIR = {
	{ "both", "", "both directions: the shipping set" },
	{ "draw", "d", "only the weapons coming out of a sheath" },
	{ "stow", "z", "only the weapons going back to a sheath" },
};

local WHEN_COND = {
	{ "alive", "h", "skip a unit at or below 0 health" },
	{ "health", "", "animate whatever the health is" },
};

local whenWindow = nil;
local WHEN_WIDTH = 250;

-- the bottom line: what was sent, and what the DLL says is in use. The two
-- differ until a sheathe change happens, which is the whole point of the
-- mod having no per-frame hook, so the line says both rather than one. This
-- is above the buttons because a button calls it once it has sent a new
-- selection, and a name is only visible below the line that declares it.
local function WhenSayState()
	if whenWindow and whenWindow.stateText then
		local v = StatsRead();
		local sent = GrammarBuild();
		if sent == "" then
			sent = "(empty: the mode file's selection)";
		end
		whenWindow.stateText:SetText("sent " .. sent .. "; in use " .. ((v and v.units) or "nothing polled yet") .. ".");
	end
end

local function WhenButton(parent, y, row, field)
	local box = CreateFrame("CheckButton", "SheatheTestWhen" .. field .. row[1],
		parent, "UICheckButtonTemplate");
	box:SetWidth(26);
	box:SetHeight(26);
	box:SetPoint("TOPLEFT", parent, "TOPLEFT", 0, y);
	getglobal("SheatheTestWhen" .. field .. row[1] .. "Text"):SetText(row[3]);
	box.whenField = field;
	box.whenLetter = row[2];
	box:SetScript("OnClick", function()
		local letter = this.whenLetter;
		if this.whenField == "Dir" then
			sel.dir = letter;
		else
			sel.alive = letter;
		end
		WhenApply("the window asked for the whole selection again");
		-- and the bottom line answers what is in use, which is the pair a
		-- player needs to see: what was sent only takes effect at the next
		-- sheathe change
		WhenSayState();
	end);
	return box;
end

local function WhenRefresh()
	for _, field in ipairs({ "Dir", "Cond" }) do
		local rows = (field == "Dir") and WHEN_DIR or WHEN_COND;
		for _, row in ipairs(rows) do
			local box = getglobal("SheatheTestWhen" .. field .. row[1]);
			local wanted = (field == "Dir") and sel.dir or sel.alive;
			if box then
				box:SetChecked(wanted == row[2]);
			end
		end
	end
end

local function WindowBuild()
	local f = CreateFrame("Frame", "SheatheTestWhenWindow", UIParent);
	f:SetWidth(WHEN_WIDTH);
	f:SetHeight(272);
	f:SetPoint("TOPLEFT", UIParent, "TOPLEFT", 40, -300);
	f:SetFrameStrata("DIALOG");
	f:SetBackdrop({
		bgFile = "Interface\\DialogFrame\\UI-DialogBox-Background",
		edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border",
		tile = true, tileSize = 16, edgeSize = 16,
		insets = { left = 8, right = 8, top = 8, bottom = 8 },
	});
	f:SetBackdropColor(0, 0, 0, 0.75);
	f:SetBackdropBorderColor(0.6, 0.6, 0.6, 1);
	f:EnableMouse(true);
	f:SetMovable(true);
	f:RegisterForDrag("LeftButton");
	f:SetScript("OnDragStart", function() this:StartMoving(); end);
	f:SetScript("OnDragStop", function() this:StopMovingOrSizing(); end);
	table.insert(UISpecialFrames, "SheatheTestWhenWindow");

	local close = CreateFrame("Button", "SheatheTestWhenClose", f,
		"UIPanelCloseButton");
	close:SetPoint("TOPRIGHT", f, "TOPRIGHT", -10, -8);

	local title = f:CreateFontString(nil, "OVERLAY", "GameFontNormal");
	title:SetPoint("TOPLEFT", f, "TOPLEFT", 12, -12);
	title:SetText("sheathe.dll: when the animation should work");

	local head = f:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall");
	head:SetPoint("TOPLEFT", f, "TOPLEFT", 12, -30);
	head:SetWidth(WHEN_WIDTH - 20);
	head:SetJustifyH("LEFT");
	head:SetText("One choice per section, ticked by clicking. Every change re-sends the whole selection" ..
				" and takes effect at the NEXT sheathe change, which is the same limit the readout names.");

	local y = -62;
	for _, field in ipairs({ "Dir", "Cond" }) do
		local rows = (field == "Dir") and WHEN_DIR or WHEN_COND;
		local sub = f:CreateFontString(nil, "OVERLAY", "GameFontNormal");
		sub:SetPoint("TOPLEFT", f, "TOPLEFT", 12, y);
		sub:SetText((field == "Dir") and "direction" or "condition");
		y = y - 20;
		for _, row in ipairs(rows) do
			WhenButton(f, y, row, field);
			y = y - 26;
		end
		y = y - 2;
	end

	local state = f:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall");
	-- the bottom line, under the last button: it is the pair that answers
	-- whether the next sheathe change will take the selection
	state:SetPoint("TOPLEFT", f, "TOPLEFT", 12, y + 4);
	state:SetWidth(WHEN_WIDTH - 20);
	state:SetJustifyH("LEFT");
	f.stateText = state;
	f:SetScript("OnShow", WhenRefresh);
	return f;
end


local function WhenToggle()
	if not HasCVar("sheatheUnits") then
		Say("no sheatheUnits control: sheathe.dll is not loaded or its control channel refused, so the window has nothing to say");
		Say("(which the log names). The mode file is then the whole setting.");
		return;
	end
	if not whenWindow then
		whenWindow = WindowBuild();
		-- a new frame is shown, and the code below is the opening: hide it so
		-- the opening can show it, which is what makes the first word open
		whenWindow:Hide();
	end
	if whenWindow:IsShown() then
		whenWindow:Hide();
		Say("the when window is hidden; /sheathe when shows it again. The selection it holds stays as it was.");
	else
		whenWindow:Show();
		WhenRefresh();
		WhenSayState();
		Say("the when window is up: click a button in each section, and the bottom line names what was sent and what the DLL is using.");
	end
end

-- the same two questions from the chat frame, for a keyboard or a preset: the
-- window and these words end in the same record, so they cannot disagree.
local function WhenSayDir(which)
	if which == "both" then
		sel.dir = "";
	elseif which == "draw" or which == "out" then
		sel.dir = "d";
	elseif which == "stow" or which == "in" then
		sel.dir = "z";
	else
		Say("/sheathe when takes both, draw or stow.");
		return;
	end
	WhenApply("the direction is now " .. GrammarBuild() .. ": d is only the unsheathe direction, z only the sheathe direction, neither both");
end

local function WhenSayDead(on)
	sel.alive = on and "h" or "";
	if on then
		WhenApply("the dead-unit condition is on: a unit whose UNIT_FIELD_HEALTH is at or below 0 keeps" ..
				" the stock change, the same test the client's own toggle makes at 0x5eb502");
	else
		WhenApply("the dead-unit condition is off: every unit the other letters name is animated," ..
				" which is where a dying npc gets a sheathe animation over its death one");
	end
end

-- ---- the notice line ---------------------------------------------------------------------
--
-- The DLL leaves one line at a time in sheatheNote, "<number> <text>", and the
-- number only moves when there is something new to say: a control took effect,
-- the channel registered, a channel could not be written. This drains it into
-- chat once per number and says nothing while the number is the same.
local noteSeen = 0;

local function NoticeTake()
	local raw = Channel("sheatheNote", NOTE_LEN);
	if raw == nil then
		return;
	end
	local _, _, digits = string.find(raw, "^%s*(%d+)");
	if not digits then
		-- no number in front: nobody has written a note yet, and the string is
		-- the registered default, all spaces
		return;
	end
	local seq = tonumber(digits);
	if not seq or seq == noteSeen then
		return;
	end
	if seq < noteSeen then
		-- a counter that went backwards is a fresh client start, and its notes
		-- are the ones that matter, so they are taken below
		Say("the note counter went back to " .. seq .. " from " .. noteSeen .. ": a fresh client start, whose notes are new.");
	end
	noteSeen = seq;
	Say(string.gsub(string.gsub(raw, "^%s*%d+%s*", ""), "%s+$", ""));
end

-- One frame does the draining, once every half second: the notices, and the
-- watch sample below. It is never hidden, because the work is guarded by the
-- counters instead: whether a hidden frame still runs its scripts is the client's
-- decision, and the guard is the part that has to be sure.
local noticeWait = 0;
local watchTicks = 0;
local watchLeft = 0;
local watchLast = nil;

local function WatchSay()
	local v = StatsRead();
	if not v then
		Say("no stats line to watch: the mod has not written one yet, so nothing reached a landing since /sheathe watch was asked for.");
		if watchLeft > 0 then
			-- keep counting down, or a watch over a dead mod never ends
			watchLeft = watchLeft - 1;
		end
		return;
	end
	local visits = tonumber(v.visits) or 0;
	if watchLast then
		Say("the landings ran " .. visits .. " times, +" .. (visits - watchLast) .. " since the last sample.");
		Say("A figure that stays put while units move around you is a hook that does not run.");
	else
		Say("watching: the landings have run " .. visits .. " times so far.");
	end
	watchLast = visits;
	watchLeft = watchLeft - 1;
end

local tickerFrame = CreateFrame("Frame");
tickerFrame:SetScript("OnUpdate", function()
	noticeWait = noticeWait - arg1;
	if noticeWait > 0 then
		return;
	end
	noticeWait = 0.5;
	NoticeTake();
	if watchLeft <= 0 then
		return;
	end
	watchTicks = watchTicks + 1;
	if watchTicks < 2 then
		return;
	end
	watchTicks = 0;
	WatchSay();
end);

-- ---- the on-screen readout -------------------------------------------------------------------

local statsFrame = nil;
local STATS_ROWS = 9;

local function StatsBuild()
	local f = CreateFrame("Frame", "SheatheTestStats", UIParent);
	f:SetWidth(380);
	f:SetHeight(26 + STATS_ROWS * 13 + 12);
	f:SetPoint("TOPLEFT", UIParent, "TOPLEFT", 40, -140);
	f:SetBackdrop({
		bgFile = "Interface\\Tooltips\\UI-Tooltip-Background",
		edgeFile = "Interface\\Tooltips\\UI-Tooltip-Border",
		tile = true, tileSize = 16, edgeSize = 16,
		insets = { left = 4, right = 4, top = 4, bottom = 4 },
	});
	f:SetBackdropColor(0, 0, 0, 0.75);
	f:SetBackdropBorderColor(0.6, 0.6, 0.6, 1);
	f:SetFrameStrata("MEDIUM");
	local title = f:CreateFontString(nil, "OVERLAY", "GameFontNormal");
	title:SetPoint("TOPLEFT", f, "TOPLEFT", 14, -10);
	title:SetText("sheathe.dll");
	f.labels = {};
	f.values = {};
	for i = 1, STATS_ROWS do
		local label = f:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall");
		label:SetPoint("TOPLEFT", f, "TOPLEFT", 14, -32 - (i - 1) * 13);
		label:SetJustifyH("LEFT");
		local value = f:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall");
		value:SetPoint("TOPRIGHT", f, "TOPRIGHT", -14, -32 - (i - 1) * 13);
		value:SetJustifyH("RIGHT");
		value:SetWidth(200);
		f.labels[i], f.values[i] = label, value;
	end
	local wait = 0;
	f:SetScript("OnUpdate", function()
		wait = wait - arg1;
		if wait > 0 then
			return;
		end
		wait = 0.25;
		local v = StatsRead();
		local rows;
		if not v then
			rows = { { "no stats line yet", "waiting for a sheathe change to poll the controls on" } };
		else
			rows = {
				{ "rung / sites hooked", (v.mode or "?") .. " / " .. (v.hooks or "?") },
				{ "flag allowed to change", v.anim },
				{ "units in use", v.units },
				{ "landings ran", v.visits },
				{ "refused kind, class, cap, direction, dead", v.refused },
				{ "different units animated", v.different },
				{ "instant the sites gave", v.flags },
				{ "lua settled / landing page", (v.lua or "?") .. " / " .. (v.page or "?") },
				{ "in-game controls (1 yes)", v.controls },
			};
		end
		local n = table.getn(rows);
		for i = 1, STATS_ROWS do
			local r = rows[i];
			local label, value = f.labels[i], f.values[i];
			if i > n then
				label:SetText("");
				value:SetText("");
			elseif not r[2] then
				label:SetText(r[1] or "");
				value:SetText("");
			else
				label:SetText(r[1]);
				label:SetTextColor(0.7, 0.7, 0.7);
				value:SetText(r[2]);
				value:SetTextColor(1, 1, 1);
			end
		end
		f:SetHeight(26 + math.min(n, STATS_ROWS) * 13 + 12);
	end);
	return f;
end

local function StatsToggle()
	if not HasCVar("sheatheStats") then
		Say("no sheatheStats CVar: sheathe.dll is not loaded, or its CVar functions were not where this WoW.exe keeps them");
		Say("(which the log names). The mode file is the whole setting either way.");
		return;
	end
	if not statsFrame then
		statsFrame = StatsBuild();
	end
	if statsFrame:IsShown() then
		statsFrame:Hide();
		Say("the readout is hidden; /sheathe stats shows it again.");
	else
		-- pad the channel before showing the frame, so the first thing the frame
		-- reads is a width the DLL can write into
		Channel("sheatheStats", STATS_LEN);
		statsFrame:Show();
		Say("the readout is up: it refreshes four times a second, and its landings-ran figure is the hook working or not.");
	end
end

-- ---- the probe -----------------------------------------------------------------------------

local function ProbeSay()
	local names = { "sheatheLoaded", "sheatheAnim", "sheatheUnits", "sheatheStats", "sheatheNote" };
	local have = 0;
	for i = 1, table.getn(names) do
		if HasCVar(names[i]) then
			have = have + 1;
		end
	end
	if have == 0 then
		Say("none of the mod's five CVars exist: either sheathe.dll is not loaded (a loader that never calls its Load leaves no log line at all)");
		Say("or the client's CVar Lookup and Register were not where this WoW.exe keeps them, which the log names.");
		Say("With no channel, the mode file is the whole setting, and the addon's controls do nothing.");
		return;
	end
	Say("the mod's channel is there: " .. have .. " of 5 CVars registered, which means the DLL found the client's Register");
	Say("and its Lua had been up a second when it registered them. Fewer than 5 names which one the client refused, in the log.");
	StatsSay();
end

-- ---- /sheathe -------------------------------------------------------------------------------

SLASH_SHEATHETEST1 = "/sheathe";

local function Run(msg)
	local command = string.lower(string.gsub(string.gsub(msg or "", "^%s+", ""), "%s+$", ""));
	if command == "" or command == "options" then
		StatsToggle();
		return;
	end
	if command == "help" then
		-- the chat frame keeps one line per AddMessage (a scrolling frame's ring
		-- puts each new line in the next slot, systems/ui/messageframe.md), so a
		-- long message is one line to read: this file breaks its long ones where
		-- a reader would look anyway.
		Say("/sheathe: the readout. /sheathe probe: what the mod has and what it decided. /sheathe stats: the readout on screen.");
		Say("/sheathe watch [seconds]: the landing counter, once a second. /sheathe on|off: the animation control.");
		Say("/sheathe units <grammar>: which units, in the mode file's letters: p every kind, k the units with no player, #1,8 class ids,");
		Say("x40 the cap on distinct units, v the log's per-change lines, d only the unsheathe direction, z only the sheathe direction,");
		Say("h skip a unit at or below 0 health. q is not one of these, and neither are the site letters w, c, t: which sites get hooked is" ..
			 " decided at load, so t, the three stow sites, comes only from sheathe-mod.mode.");
		Say("/sheathe when: the window that asks the same two questions with buttons. /sheathe when both|draw|stow" ..
				 " and /sheathe dead on|off are the same two questions from the chat frame.");
		Say("/sheathe reset: the mode file's selection. /sheathe note: the mod's last note now.");
		Say("A control takes effect at the next sheathe change, so /sheathe watch is how you see one.");
		return;
	end
	if command == "probe" then
		ProbeSay();
		return;
	end
	if command == "stats" then
		StatsToggle();
		return;
	end
	if command == "note" then
		NoticeTake();
		return;
	end
	if command == "on" or command == "off" then
		AnimSet(command == "on");
		return;
	end
	if command == "reset" then
		UnitsSet("");
		return;
	end
	local _, _, secs = string.find(command, "^watch%s*(%d*)$");
	if secs then
		watchLeft = tonumber(secs) or 10;
		watchTicks = 0;
		watchLast = nil;
		Say("watching the landing counter for " .. watchLeft .. " sample(s), one a second. A crowded place is where this answers at all.");
		return;
	end
	local _, _, which = string.find(command, "^when%s+(%a*)$");
	if which then
		WhenSayDir(which);
		return;
	end
	local _, _, how = string.find(command, "^dead%s*(%a*)$");
	if how then
		WhenSayDead(how ~= "off");
		return;
	end
	if command == "when" then
		WhenToggle();
		return;
	end
	local _, _, units = string.find(command, "^units%s*(.*)$");
	if units then
		UnitsSet(units);
		return;
	end
	Say("not a /sheathe command: try probe, stats, when, watch, on, off, units, dead, reset, note.");
end

SlashCmdList["SHEATHETEST"] = function(msg)
	Run(msg);
end;

-- The key bindings call this instead of SlashCmdList, so the keys and the slash
-- command answer the same way (the sibling addon's shape).
function SheatheTest_Command(command)
	Run(command);
end

-- ---- the key bindings -----------------------------------------------------------------------

BINDING_HEADER_SHEATHETEST            = "SheatheTest";
BINDING_NAME_SHEATHETEST_PROBE        = "Probe (say what the mod has)";
BINDING_NAME_SHEATHETEST_STATS        = "Show or hide the readout";
BINDING_NAME_SHEATHETEST_ON           = "Animate on";
BINDING_NAME_SHEATHETEST_OFF          = "Animate off";
BINDING_NAME_SHEATHETEST_WATCH        = "Watch the counter for 10 s";
BINDING_NAME_SHEATHETEST_RESET        = "Units: back to the mode file";
BINDING_NAME_SHEATHETEST_WHEN         = "Open or close the when window";
BINDING_NAME_SHEATHETEST_WHENDRAW     = "Direction: only the unsheathe";
BINDING_NAME_SHEATHETEST_WHENSTOW     = "Direction: only the sheathe";
BINDING_NAME_SHEATHETEST_WHENBOTH     = "Direction: both ways";
BINDING_NAME_SHEATHETEST_DEAD         = "Skip units at 0 health";
BINDING_NAME_SHEATHETEST_ALIVE        = "Animate whatever the health is";
