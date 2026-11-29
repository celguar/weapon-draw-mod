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
			Say("the " .. name .. " CVar came back " .. string.len(raw) .. " characters long, not the " .. len .. " it was registered with, because the client saved it trimmed: it is padded back here and the mod writes its current line into it at its next poll.");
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
--   mode=a;hooks=wc;anim=1;units=player kinds, any class;visits=17;
--   refused=0,0,0;different=9;flags=1,1;lua=1;page=31c0000
-- mode is the rung, hooks which site installed (w the watcher, c the reconcile's
-- fallback), anim whether the flag is allowed to change now, units the selection
-- the gates are using, visits how many times a landing ran, refused how many of
-- those the kind gate, the class list and the unit cap each said no to, different
-- how many distinct units were given the animation, flags the instant the two
-- sites last handed the setter (0 animates, 1 the stock at-once change), lua
-- whether the client's Lua was up when the CVars were registered, and page the
-- landing page the install named.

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
		Say("no sheatheStats CVar: the mod is not loaded, or its CVar functions are not where this WoW.exe keeps them, which the log names: the mode file is then the whole setting.");
		return;
	end
	local v = StatsRead();
	if not v then
		Say("the stats line has not been written yet: the mod reads its controls at a sheathe change, so make one happen (change gear, start an attack, let a remote player sheathe) and ask again.");
		return;
	end
	Say("mode " .. G(v, "mode") .. ", hooks " .. G(v, "hooks") .. ", anim " .. G(v, "anim") .. ", units " .. G(v, "units") .. ", landings ran " .. G(v, "visits") .. ", refused kind/class/cap " .. G(v, "refused") .. ", different units " .. G(v, "different") .. ", instant the sites gave " .. G(v, "flags") .. ".");
end

-- ---- the two controls ----------------------------------------------------------------------

local function AnimSet(on)
	if not HasCVar("sheatheAnim") then
		Say("no sheatheAnim control: the mod is not loaded or its control channel refused, so only the mode file sets this run.");
		return;
	end
	SetCVar("sheatheAnim", on and "1" or "0");
	Say("sheatheAnim is " .. (on and "1, the flag changes and the client's own animation path runs" or "0, the stock at-once change is kept") .. ". It takes effect at the next sheathe change, and the log and the flags figure both answer whether it did.");
end

-- sheatheUnits carries the mode file's own grammar, so the letters mean the same
-- thing here as they do in sheathe-mod.mode: p every kind, k only the units whose
-- player bit is clear, #1,8,11 class ids (1 warrior, 2 hunter, 3 paladin, 4 rogue,
-- 5 priest, 7 shaman, 8 mage, 9 warlock, 11 druid), x40 the cap on distinct units,
-- v the log's per-change lines. Empty means "back to what the mode file asked for".
-- The rung and which site gets hooked are NOT in here: which site is hooked is a
-- decision the install made once, and nothing later can unhook a site.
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
	SetCVar("sheatheUnits", text);
	Say("units are now " .. text .. ". The mod parses it at the next sheathe change; a letter it does not know is logged and skipped, and the units figure in the stats line is what answers what took effect.");
end

-- ---- the notice line -----------------------------------------------------------------------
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
		Say("the landings ran " .. visits .. " times, +" .. (visits - watchLast) .. " since the last sample. A figure that stays put while units move around you is a hook that does not run.");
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
local STATS_ROWS = 8;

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
				{ "refused kind, class, cap", v.refused },
				{ "different units animated", v.different },
				{ "instant the sites gave", v.flags },
				{ "lua settled / landing page", (v.lua or "?") .. " / " .. (v.page or "?") },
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
		Say("no sheatheStats CVar: sheathe.dll is not loaded, or its CVar functions were not where this WoW.exe keeps them, which the log names: the mode file is the whole setting either way.");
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
		Say("none of the mod's five CVars exist: either sheathe.dll is not loaded (a loader that never calls its Load leaves no log line at all) or the client's CVar functions were not where this WoW.exe keeps them, which the log names. The mode file is the whole setting in that case.");
		return;
	end
	Say("the mod's channel is there: " .. have .. " of 5 CVars registered, which means the DLL found the client's Register and its Lua had been up a second when it registered them.");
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
		Say("/sheathe: the readout. /sheathe probe: what the mod has and what it decided. /sheathe stats: the readout on screen. /sheathe watch [seconds]: the landing counter, once a second. /sheathe on|off: the animation control. /sheathe units <grammar>: which units, in the mode file's letters (p every kind, k the units with no player, #1,8 class ids, x40 the cap on distinct units, v the log's per change lines). /sheathe reset: the mode file's selection. /sheathe note: the mod's last note now. A control takes effect at the next sheathe change, so watch is how you see one.");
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
	local _, _, units = string.find(command, "^units%s*(.*)$");
	if units then
		UnitsSet(units);
		return;
	end
	Say("not a /sheathe command: try probe, stats, watch, on, off, units, reset, note.");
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
