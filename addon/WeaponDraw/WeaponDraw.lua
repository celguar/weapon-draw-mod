-- Weapon Draw: the in-game readout and controls for weapondraw.dll.
--
-- A 1.12 addon has one way to talk to a .dll: the CVar. weapondraw.dll registers
-- its own CVars (sheatheLoaded, sheatheAnim, sheatheUnits, sheatheStats,
-- sheatheNote, sheatheQuiver) with the client's own Register at 0x63db90 about a
-- second after the client's Lua comes up, so this file can ask whether the mod is
-- there at all: GetCVar of a name the client never registered raises a Lua error,
-- which is what HasCVar below catches, and it is what makes the game's Defaults
-- button answer with the mod's own values. The other half of this contract is
-- the header of the in-game control channel in src/mod.c.
--
-- One limit decides how to read everything here: the mod has no per-frame hook.
-- It hooks the sheathe machinery, so it reads its controls at the moment a
-- sheathe change happens. Every control below takes effect at the NEXT such
-- change; a crowded city answers in milliseconds and a lone stand answers
-- never, which is the same fact the log's "the landings ran N times" line
-- carries. /weapondraw watch is how you watch one happen.

local function Say(text)
	DEFAULT_CHAT_FRAME:AddMessage("|cff88cc88Weapon Draw|r: " .. text);
end

-- The debug switch, /weapondraw debug. With it on, the mod's notes come into
-- chat as they are written, the window's sent/in-use line answers, and the
-- watch carries its explanation; with it off, chat keeps the answers to
-- commands and the window keeps its drop-downs and its checkbox. A session's
-- switch: the note channel is only ever one line deep, so leaving it undrained
-- loses nothing but the telling.
local debugMode = false;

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
--   mode=a;hooks=wct1t2t3t4t5o1o2o3o4o5;anim=1;quiver=0;units=player kinds, any
--   class, no cap, both directions, any health;visits=17;refused=0,0,0,0,0;
--   different=9;flags=t1t4;lua=1;page=31c0000;controls=1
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
-- says whether a run even had a way to be told anything. quiver is the odd one
-- out: not a state but a tally, how many unequips the mod has kept since the
-- install -- the quiver or ammo pouch the stock client takes off the body when
-- the weapons go back -- which stays 0 while the sheatheQuiver control says 0.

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
	Say("landings ran " .. G(v, "visits") .. ", quiver unequips kept " .. G(v, "quiver") .. ", refused kind/class/cap/direction/dead " .. G(v, "refused") .. ", different units " .. G(v, "different") .. ".");
	Say("the sites whose resumed calls were last handed the animation, in the same letters as hooks, are " .. G(v, "flags") .. " (a dash is none, and a site never visited since the install is not in the list).");
	Say("controls " .. G(v, "controls") .. " (1 is the in-game controls exist, 0 the mode file asked for none).");
end

-- ---- the controls ----------------------------------------------------------------------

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

-- The quiver's control, and the only one that is a plain yes-or-no: no grammar
-- letter, no window drop-down, just the sheatheQuiver CVar and the window's
-- checkbox. The stock client takes the quiver or ammo pouch off the body
-- whenever the weapons go back; with the control on the mod refuses that
-- unequip and the pouch stays on. It is read like every other control, at the
-- next sheathe change, and the stats' quiver figure counts the unequips kept
-- since the install.
local function QuiverSet(on)
	if not HasCVar("sheatheQuiver") then
		Say("no sheatheQuiver control: the mod is not loaded or its control channel refused, so the stock unequip of the quiver stands.");
		return;
	end
	SetCVar("sheatheQuiver", on and "1" or "0");
	Say("the quiver is " .. (on and "kept on: the stock unequip of the quiver or ammo pouch on a weapon change is refused" or "taken off as stock: the client unequips it whenever the weapons go back"));
	Say("It takes effect at the next sheathe change, and the stats' quiver figure counts the unequips kept since the install.");
end

-- ---- the grammar record, and the string it stands for ---------------------------------

-- The window is not a second setting. The two questions it asks -- which way the
-- weapons go, and whether a unit at 0 health counts -- are letters of the same
-- grammar the mode file and the sheatheUnits control already carry, so the window
-- only has to turn buttons into that string. What that means for keeping the
-- whole grammar: everything the grammar can say is remembered in one record, in
-- grammar fragments, and every change re-sends the whole string, so changing the
-- direction cannot quietly drop a class list or a cap typed by hand through
-- /weapondraw units -- GrammarParse fills the same record from whatever string was
-- last sent, which is what keeps the panel from rewriting a selection made
-- outside it.

local sel = { kind = "", dir = "", alive = "", classes = "", cap = "", verbose = "" };

-- the record emptied: the empty control string means the mode file's own
-- selection, so a reset cannot leave letters behind for a later button to send
local function SelClear()
	sel.kind = "";
	sel.dir = "";
	sel.alive = "";
	sel.classes = "";
	sel.cap = "";
	sel.verbose = "";
end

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
-- thing here as they do in weapondraw-mod.mode: p every kind, k only the units whose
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
		-- the DLL reads an empty control as the mode file's own snapshot, and
		-- the record empties with it, so a later button re-sends the empty
		-- string rather than the letters the reset just gave up
		SetCVar("sheatheUnits", "");
		SelClear();
		Say("units are back to what the mode file asked for; the units figure in the stats line names what is in use now.");
		return;
	end
	-- the record is filled from what was sent, so a change made through the window
	-- or through /weapondraw when later carries the letters typed here instead of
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

-- ---- the Weapon Draw window ---------------------------------------------------------------------
--
-- /weapondraw opens this window: the mod's questions. The first two, when to
-- animate and what units, are each answered by one drop-down of choices instead
-- of a box of checkboxes: a drop-down cannot show two choices ticked at once,
-- which is what the old boxes did when a section was clicked twice and read as
-- broken; one choice per drop-down is the radio behaviour the boxes were meant
-- to have. The third, the quiver, is a plain yes-or-no and gets the one
-- checkbox it is. The shape is the sibling addon's window
-- (ComfyAtmosphereWindow in comfyatmosphere): a dialog frame with the dialog's
-- own background, the border on a frame of its own above the controls, the
-- title in the dialog's header, a close X, a button at the bottom, and the name
-- in UISpecialFrames so Escape closes it.
--
-- Section one, when to animate, is the sheatheAnim control and the direction
-- letter of sheatheUnits in one choice: never is anim 0, weapon draw is anim 1
-- with d, back to sheath is anim 1 with z, and both is anim 1 with neither,
-- the shipping set. Section two, what units, is the kind letter alone: nothing
-- for the player units the client does not control -- the shipping set, and
-- the active player is left to the client's own toggle whatever the letter --
-- p for every kind with a body model, k for the ones whose player bit is
-- clear. Section three, the quiver, is the sheatheQuiver control alone: one
-- checkbox, kept on or taken off as stock, and the only control here that is
-- not a letter of the grammar. Everything else the grammar carries -- the class
-- list, the cap, the health condition -- is untouched by these sections, and
-- every change to the grammar re-sends the whole string, the same rule the chat
-- commands keep.
--
-- The line under the controls answers what was sent and what the DLL says it
-- is using; the two differ until the next sheathe change, which is the mod's
-- one limit, and the hint names it.

local window = nil;
local winWhen = nil;
local winUnits = nil;
local winQuiver = nil;
local winState = nil;

-- The window is wide enough for the drop-downs to sit clear of the border's
-- inner edge: the longest choice, "NPCs, pets and creatures", sets the
-- drop-down width, and the frame widens around it rather than the text being
-- allowed to touch the rim. This client's drop-down template hangs its arrow
-- button off the frame's right edge -- the field is the frame's width and the
-- arrow reaches past it -- so the window is wider than both, and the arrow
-- ends inside the border with room to spare.
local WIN_WIDTH = 352;
local WIN_HEIGHT = 312;
local WIN_X = 26;
local WIN_DD = 248;

-- The two sections in the order the window lists them. value is what the
-- selection stands for, label what the drop-down shows, desc the tooltip.
local WHEN_CHOICES = {
	{ value = "never", label = "Never",
	  desc = "No animation at all: the stock at-once change, the same as /weapondraw off." },
	{ value = "draw", label = "Weapon draw",
	  desc = "Only the weapons coming out of a sheath animate, the unsheathe direction." },
	{ value = "stow", label = "Back to sheath",
	  desc = "Only the weapons going back to a sheath animate, the sheathe direction." },
	{ value = "both", label = "Both",
	  desc = "Both directions animate, the shipping set, the same as /weapondraw on." },
};

local UNITS_CHOICES = {
	{ value = "", label = "Other players",
	  desc = "The player units the client does not control: the shipping set." },
	{ value = "p", label = "Everyone",
	  desc = "Players, pets, creatures and totems: every kind with a body model." },
	{ value = "k", label = "NPCs, pets and creatures",
	  desc = "Only the units whose player bit is clear: pets, creatures, totems and npcs." },
};

local function ChoiceLabel(choices, value)
	for _, c in ipairs(choices) do
		if c.value == value then
			return c.label;
		end
	end
	return value or "";
end

-- What the two controls stand for right now: the anim control and the
-- direction letter for section one, the kind letter for section two.
local function WhenCurrent()
	if Get("sheatheAnim") ~= "1" then
		return "never";
	end
	if sel.dir == "d" then
		return "draw";
	end
	if sel.dir == "z" then
		return "stow";
	end
	return "both";
end

local function UnitsCurrent()
	return sel.kind;
end

-- the line that answers: what was sent, and what the DLL says it is using.
-- The two differ until a sheathe change happens, which is the whole point of
-- the mod having no per-frame hook, so the line says both rather than one.
local function WindowSayState()
	if not winState then
		return;
	end
	if not debugMode then
		-- the sent/in-use line is debug output: a player does not read it, and
		-- the two drop-downs above answer the same questions in words
		winState:SetText("");
		return;
	end
	local v = StatsRead();
	local sent = GrammarBuild();
	if sent == "" then
		sent = "(empty: the mode file's selection)";
	end
	local text = "sent " .. sent .. "; in use " .. ((v and v.units) or "nothing polled yet");
	if not HasCVar("sheatheAnim") or not HasCVar("sheatheUnits") then
		text = "the mod's controls are not registered, so nothing here is set; " .. text;
	end
	winState:SetText(text);
end

-- The debug switch itself: one command turns the extra output on and off, and
-- the window's line follows it at once.
local function DebugToggle()
	debugMode = not debugMode;
	if debugMode then
		Say("debug output is on: the mod's notes, the window's sent/in-use line and the watch's explanation come into chat.");
		Say("The figures answer the same either way: /weapondraw stats and /weapondraw watch.");
	else
		Say("debug output is off: chat keeps the answers to commands, and the window keeps its drop-downs.");
	end
	WindowSayState();
end

-- A choice from the window: the same record and the same whole-string send
-- the chat commands use, minus the chat lines, because the window's own line
-- answers instead.
local function WhenPick(value)
	if HasCVar("sheatheAnim") then
		SetCVar("sheatheAnim", value == "never" and "0" or "1");
	end
	if value ~= "never" then
		sel.dir = (value == "draw") and "d" or ((value == "stow") and "z" or "");
		if HasCVar("sheatheUnits") then
			SetCVar("sheatheUnits", GrammarBuild());
		end
	end
	WindowSayState();
end

local function UnitsPick(value)
	sel.kind = value;
	if HasCVar("sheatheUnits") then
		SetCVar("sheatheUnits", GrammarBuild());
	end
	WindowSayState();
end

-- The two drop-downs, built the way this client builds them: 1.12 calls the
-- init function and the entry's click function with no arguments, the entry
-- button is `this` and its id is its place in the list, so the pick reads the
-- choice out of the list by that id rather than out of a captured loop
-- variable, which in this language would be the last one for every entry.
local function WhenInit()
	for _, choice in ipairs(WHEN_CHOICES) do
		local info = {};
		info.text = choice.label;
		info.func = function()
			local pick = WHEN_CHOICES[this:GetID()];
			WhenPick(pick.value);
			UIDropDownMenu_SetText(pick.label, winWhen);
			UIDropDownMenu_SetSelectedValue(winWhen, pick.value);
		end;
		info.checked = (WhenCurrent() == choice.value);
		UIDropDownMenu_AddButton(info);
	end
end

local function UnitsInit()
	for _, choice in ipairs(UNITS_CHOICES) do
		local info = {};
		info.text = choice.label;
		info.func = function()
			local pick = UNITS_CHOICES[this:GetID()];
			UnitsPick(pick.value);
			UIDropDownMenu_SetText(pick.label, winUnits);
			UIDropDownMenu_SetSelectedValue(winUnits, pick.value);
		end;
		info.checked = (UnitsCurrent() == choice.value);
		UIDropDownMenu_AddButton(info);
	end
end

-- The tooltip of a drop-down: the label of the choice it stands for and what
-- that choice means, the way the sibling's controls carry their descriptions.
local function DDTooltip(choices, curfn)
	return function()
		local v = curfn();
		for _, c in ipairs(choices) do
			if c.value == v then
				GameTooltip:SetOwner(this, "ANCHOR_RIGHT");
				GameTooltip:SetText(c.label, 1, 1, 1);
				GameTooltip:AddLine(c.desc, 1, 1, 1, 1);
				GameTooltip:Show();
				return;
			end
		end
	end;
end

-- What the drop-downs answer with, taken from the record the control channel
-- last carried, so a change made in chat or by hand between shows is what the
-- window shows rather than what it last sent itself.
local function WindowRefresh()
	local cur = Get("sheatheUnits");
	if cur ~= nil then
		if cur == "" then
			SelClear();
		else
			GrammarParse(cur);
		end
	end
	if winWhen then
		UIDropDownMenu_SetText(ChoiceLabel(WHEN_CHOICES, WhenCurrent()), winWhen);
	end
	if winUnits then
		UIDropDownMenu_SetText(ChoiceLabel(UNITS_CHOICES, UnitsCurrent()), winUnits);
	end
	if winQuiver then
		-- the tick answers what the CVar says, so a change made in chat or by
		-- hand between shows is what the window shows rather than what it last
		-- sent itself; a CVar that is not there reads as unticked
		winQuiver:SetChecked(Get("sheatheQuiver") == "1");
	end
	WindowSayState();
end

local function WindowBuild()
	local f = CreateFrame("Frame", "SheatheTestWindow", UIParent);
	f:SetWidth(WIN_WIDTH);
	f:SetHeight(WIN_HEIGHT);
	f:SetPoint("CENTER", UIParent, "CENTER", 0, 0);
	f:SetFrameStrata("DIALOG");
	f:SetBackdrop({
		bgFile = "Interface\\DialogFrame\\UI-DialogBox-Background",
		tile = true, tileSize = 32,
		insets = { left = 11, right = 12, top = 12, bottom = 11 },
	});
	f:EnableMouse(true);
	f:SetMovable(true);
	f:RegisterForDrag("LeftButton");
	f:SetScript("OnDragStart", function() this:StartMoving(); end);
	f:SetScript("OnDragStop", function() this:StopMovingOrSizing(); end);
	f:SetScript("OnShow", WindowRefresh);
	table.insert(UISpecialFrames, "SheatheTestWindow");

	-- The border on a frame of its own, above the controls: a frame draws its
	-- backdrop under its children, so this covers their outer edges. It takes
	-- no mouse, and the title and the close button go above it.
	local rim = CreateFrame("Frame", "SheatheTestWindowRim", f);
	rim:SetAllPoints(f);
	rim:SetBackdrop({
		edgeFile = "Interface\\DialogFrame\\UI-DialogBox-Border",
		edgeSize = 32,
		insets = { left = 11, right = 12, top = 12, bottom = 11 },
	});
	rim:SetFrameLevel(f:GetFrameLevel() + 10);

	-- The title in the dialog's own header, gold as the sibling's window has it
	local header = rim:CreateTexture(nil, "ARTWORK");
	header:SetTexture("Interface\\DialogFrame\\UI-DialogBox-Header");
	header:SetWidth(256);
	header:SetHeight(64);
	header:SetPoint("TOP", f, "TOP", 0, 12);
	local title = rim:CreateFontString(nil, "OVERLAY", "GameFontNormal");
	title:SetPoint("TOP", header, "TOP", 0, -14);
	title:SetText("Weapon Draw");
	title:SetTextColor(1, 0.82, 0, 1);

	local close = CreateFrame("Button", "SheatheTestWindowClose", f, "UIPanelCloseButton");
	close:SetPoint("TOPRIGHT", f, "TOPRIGHT", -3, -3);
	close:SetFrameLevel(rim:GetFrameLevel() + 1);

	-- Section one: when to animate
	local label1 = f:CreateFontString(nil, "OVERLAY", "GameFontNormal");
	label1:SetPoint("TOPLEFT", f, "TOPLEFT", WIN_X, -40);
	label1:SetText("When to animate");
	label1:SetTextColor(1, 0.82, 0, 1);

	winWhen = CreateFrame("Frame", "SheatheTestWhenDrop", f, "UIDropDownMenuTemplate");
	winWhen:SetPoint("TOPLEFT", f, "TOPLEFT", WIN_X, -62);
	UIDropDownMenu_SetWidth(WIN_DD, winWhen);
	-- the choice read out from the left, as a list is read: this client's
	-- template sets its own justification, and the switch is the one the API
	-- carries (justification first, frame second, the way 1.12 spells it)
	UIDropDownMenu_JustifyText("LEFT", winWhen);
	UIDropDownMenu_Initialize(winWhen, WhenInit);
	winWhen:SetScript("OnEnter", DDTooltip(WHEN_CHOICES, WhenCurrent));
	winWhen:SetScript("OnLeave", GameTooltip_Hide);

	-- Section two: what units the animation is shown for
	local label2 = f:CreateFontString(nil, "OVERLAY", "GameFontNormal");
	label2:SetPoint("TOPLEFT", f, "TOPLEFT", WIN_X, -106);
	label2:SetText("Show animation for");
	label2:SetTextColor(1, 0.82, 0, 1);

	winUnits = CreateFrame("Frame", "SheatheTestUnitsDrop", f, "UIDropDownMenuTemplate");
	winUnits:SetPoint("TOPLEFT", f, "TOPLEFT", WIN_X, -128);
	UIDropDownMenu_SetWidth(WIN_DD, winUnits);
	UIDropDownMenu_JustifyText("LEFT", winUnits);
	UIDropDownMenu_Initialize(winUnits, UnitsInit);
	winUnits:SetScript("OnEnter", DDTooltip(UNITS_CHOICES, UnitsCurrent));
	winUnits:SetScript("OnLeave", GameTooltip_Hide);

	-- Section three: the quiver, the one control that is not a letter of the
	-- grammar. A checkbox of its own, built the way the sibling's options carry
	-- theirs: the box, its text, and the click that sends the CVar. This client
	-- toggles the checked flag before it runs the click (systems/ui/button.md in
	-- benilla-re), so OnClick reads the state the tick is about to answer with
	-- out of this:GetChecked(); with no CVar to send to the tick goes back and
	-- QuiverSet says why.
	winQuiver = CreateFrame("CheckButton", "SheatheTestQuiverBox", f, "UICheckButtonTemplate");
	winQuiver:SetWidth(26);
	winQuiver:SetHeight(26);
	winQuiver:SetPoint("TOPLEFT", f, "TOPLEFT", WIN_X, -156);
	getglobal(winQuiver:GetName() .. "Text"):SetText("Keep the quiver and ammo pouch on");
	winQuiver:SetScript("OnEnter", function()
		GameTooltip:SetOwner(this, "ANCHOR_RIGHT");
		GameTooltip:SetText("Quiver and ammo pouch", 1, 1, 1);
		GameTooltip:AddLine("Ticked: the mod refuses the stock unequip of the quiver or ammo pouch when the weapons go back, and it stays on the body. Unticked: the stock client hides it.", 1, 1, 1, 1);
		GameTooltip:AddLine("It takes effect at the next sheathe change, and the stats' quiver figure counts the unequips kept since.", 0.7, 0.7, 0.7, 1);
		GameTooltip:Show();
	end);
	winQuiver:SetScript("OnLeave", GameTooltip_Hide);
	winQuiver:SetScript("OnClick", function()
		if not HasCVar("sheatheQuiver") then
			this:SetChecked(false);
		end
		QuiverSet(this:GetChecked());
	end);

	-- The hint and the line that answers, under the checkbox
	local hint = f:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall");
	hint:SetPoint("TOPLEFT", f, "TOPLEFT", WIN_X, -196);
	hint:SetWidth(WIN_WIDTH - WIN_X * 2);
	hint:SetJustifyH("LEFT");
	hint:SetTextColor(0.7, 0.7, 0.7, 1);
	hint:SetText("A choice takes effect at the next sheathe change, which is when the mod reads its controls.");

	winState = f:CreateFontString(nil, "OVERLAY", "GameFontHighlightSmall");
	winState:SetPoint("TOPLEFT", f, "TOPLEFT", WIN_X, -228);
	winState:SetWidth(WIN_WIDTH - WIN_X * 2);
	winState:SetJustifyH("LEFT");

	-- The close button at the bottom right, as the sibling's window has it
	local done = CreateFrame("Button", "SheatheTestWindowDone", f, "UIPanelButtonTemplate");
	done:SetWidth(72);
	done:SetHeight(22);
	done:SetPoint("BOTTOMRIGHT", f, "BOTTOMRIGHT", -WIN_X, 12);
	done:SetText("Close");
	done:SetScript("OnClick", function() f:Hide(); end);

	return f;
end

local function WindowToggle()
	if not HasCVar("sheatheAnim") and not HasCVar("sheatheUnits") then
		Say("neither of the mod's controls is registered: weapondraw.dll is not loaded, or its control channel refused,");
		Say("so the window has nothing to set. The log names which it was, and the mode file is the whole setting.");
		return;
	end
	if not window then
		window = WindowBuild();
		-- a new frame is shown, and the code below is the opening: hide it so
		-- the opening can show it, which is what makes the first word open
		window:Hide();
	end
	-- no chat line either way: the window coming and going is its own answer,
	-- and a toggle that announces itself is the chatter the debug switch exists
	-- to keep out of the chat frame
	if window:IsShown() then
		window:Hide();
	else
		window:Show();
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
		Say("/weapondraw when takes both, draw or stow.");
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

local function NoticeTake(force)
	if not force and not debugMode then
		-- the drain is debug output: with the switch off the notes stay in the
		-- CVar, and /weapondraw note still takes the newest one on demand
		return;
	end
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
		Say("no stats line to watch: the mod has not written one yet, so nothing reached a landing since /weapondraw watch was asked for.");
		if watchLeft > 0 then
			-- keep counting down, or a watch over a dead mod never ends
			watchLeft = watchLeft - 1;
		end
		return;
	end
	local visits = tonumber(v.visits) or 0;
	if watchLast then
		Say("the landings ran " .. visits .. " times, +" .. (visits - watchLast) .. " since the last sample.");
		if debugMode then
			Say("A figure that stays put while units move around you is a hook that does not run.");
		end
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
	-- the window's answer line, so its "in use" figure keeps up with the mod
	-- without the window having to poll on its own
	if window and window:IsShown() then
		WindowSayState();
	end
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
local STATS_ROWS = 10;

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
	title:SetText("weapondraw.dll");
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
				{ "quiver unequips kept", v.quiver },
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
		Say("no sheatheStats CVar: weapondraw.dll is not loaded, or its CVar functions were not where this WoW.exe keeps them");
		Say("(which the log names). The mode file is the whole setting either way.");
		return;
	end
	if not statsFrame then
		statsFrame = StatsBuild();
	end
	if statsFrame:IsShown() then
		statsFrame:Hide();
		Say("the readout is hidden; /weapondraw stats shows it again.");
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
	local names = { "sheatheLoaded", "sheatheAnim", "sheatheUnits", "sheatheStats", "sheatheNote", "sheatheQuiver" };
	local have = 0;
	for i = 1, table.getn(names) do
		if HasCVar(names[i]) then
			have = have + 1;
		end
	end
	if have == 0 then
		Say("none of the mod's six CVars exist: either weapondraw.dll is not loaded (a loader that never calls its Load leaves no log line at all)");
		Say("or the client's CVar Lookup and Register were not where this WoW.exe keeps them, which the log names.");
		Say("With no channel, the mode file is the whole setting, and the addon's controls do nothing.");
		return;
	end
	Say("the mod's channel is there: " .. have .. " of 6 CVars registered, which means the DLL found the client's Register");
	Say("and its Lua had been up a second when it registered them. Fewer than 6 names which one the client refused, in the log.");
	StatsSay();
end

-- ---- /weapondraw ----------------------------------------------------------------------------

-- /weapondraw is the name the .dll carries; /sheathe is the old name and
-- answers the same, so a binding, a habit or an old note keeps working.
SLASH_WEAPONDRAW1 = "/weapondraw";
SLASH_SHEATHETEST1 = "/sheathe";

local function Run(msg)
	local command = string.lower(string.gsub(string.gsub(msg or "", "^%s+", ""), "%s+$", ""));
	if command == "" or command == "options" then
		WindowToggle();
		return;
	end
	if command == "help" then
		-- the chat frame keeps one line per AddMessage (a scrolling frame's ring
		-- puts each new line in the next slot, systems/ui/messageframe.md), so a
		-- long message is one line to read: this file breaks its long ones where
		-- a reader would look anyway.
		Say("/weapondraw: the Weapon Draw window. /weapondraw probe: what the mod has and what it decided. /weapondraw stats: the readout on screen.");
		Say("/weapondraw watch [seconds]: the landing counter, once a second. /weapondraw on|off: the animation control.");
		Say("/weapondraw units <grammar>: which units, in the mode file's letters: p every kind, k the units with no player, #1,8 class ids,");
		Say("x40 the cap on distinct units, v the log's per-change lines, d only the unsheathe direction, z only the sheathe direction,");
		Say("h skip a unit at or below 0 health. q is not one of these, and neither are the site letters w, c, t: which sites get hooked is" ..
			 " decided at load, so t, the three stow sites, comes only from weapondraw-mod.mode.");
		Say("/weapondraw when both|draw|stow and /weapondraw dead on|off: the window's questions from the chat frame.");
		Say("/weapondraw quiver on|off: the window's checkbox: on keeps the quiver or ammo pouch on the body when the weapons go back, off lets the stock client hide it.");
		Say("/weapondraw reset: the mode file's selection. /weapondraw note: the mod's last note now. /weapondraw debug: the mod's notes," ..
			 " the window's sent/in-use line and the watch's explanation in chat.");
		Say("A control takes effect at the next sheathe change, so /weapondraw watch is how you see one. /sheathe is the old name: it answers the same.");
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
		NoticeTake(true);
		return;
	end
	if command == "debug" then
		DebugToggle();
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
	local _, _, quiver = string.find(command, "^quiver%s*(%a*)$");
	if quiver then
		if quiver == "on" then
			QuiverSet(true);
		elseif quiver == "off" then
			QuiverSet(false);
		else
			Say("/weapondraw quiver takes on or off: on keeps the quiver or ammo pouch on the body, off lets the stock client hide it.");
		end
		return;
	end
	if command == "when" then
		WindowToggle();
		return;
	end
	local _, _, units = string.find(command, "^units%s*(.*)$");
	if units then
		UnitsSet(units);
		return;
	end
	Say("not a /weapondraw command: try probe, stats, when, watch, on, off, units, dead, quiver, reset, note, debug.");
end

SlashCmdList["WEAPONDRAW"] = function(msg)
	Run(msg);
end;
SlashCmdList["SHEATHETEST"] = function(msg)
	Run(msg);
end;

-- The key bindings call this instead of SlashCmdList, so the keys and the slash
-- command answer the same way (the sibling addon's shape).
function SheatheTest_Command(command)
	Run(command);
end

-- ---- the key bindings -----------------------------------------------------------------------

BINDING_HEADER_SHEATHETEST            = "Weapon Draw";
BINDING_NAME_SHEATHETEST_PROBE        = "Probe (say what the mod has)";
BINDING_NAME_SHEATHETEST_STATS        = "Show or hide the readout";
BINDING_NAME_SHEATHETEST_ON           = "Animate on";
BINDING_NAME_SHEATHETEST_OFF          = "Animate off";
BINDING_NAME_SHEATHETEST_WATCH        = "Watch the counter for 10 s";
BINDING_NAME_SHEATHETEST_RESET        = "Units: back to the mode file";
BINDING_NAME_SHEATHETEST_WHEN         = "Open or close the Weapon Draw window";
BINDING_NAME_SHEATHETEST_WHENDRAW     = "Direction: only the unsheathe";
BINDING_NAME_SHEATHETEST_WHENSTOW     = "Direction: only the sheathe";
BINDING_NAME_SHEATHETEST_WHENBOTH     = "Direction: both ways";
BINDING_NAME_SHEATHETEST_DEAD         = "Skip units at 0 health";
BINDING_NAME_SHEATHETEST_ALIVE        = "Animate whatever the health is";
BINDING_NAME_SHEATHETEST_QUIVERON     = "Quiver: keep it on the body";
BINDING_NAME_SHEATHETEST_QUIVEROFF    = "Quiver: let the stock client hide it";
