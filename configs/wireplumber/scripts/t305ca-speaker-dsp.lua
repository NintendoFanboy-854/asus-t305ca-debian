-- Apply the ICEsound-derived EQ on the internal speaker / internal mic routes
-- and flatten it for headphones / headset mic, by updating the filter-chain
-- control values through the node Props param.
cutils = require ("common-utils")
log = Log.open_topic ("s-node")

local SPK_EQ = {
  { "eq1", 247.0, 1.0, -1.9 }, { "eq2", 291.0, 4.0, -3.0 },
  { "eq3", 400.0, 4.0, -8.0 }, { "eq4", 636.0, 4.0, -6.0 },
  { "eq5", 2113.0, 2.2, -4.0 }, { "eq6", 4283.0, 1.8, -6.1 },
  { "eq7", 6063.0, 1.7, -5.9 },
}
local DMIC_EQ = {
  { "dmic_eq1", 1000.0, 1.97, -3.0 }, { "dmic_eq2", 6000.0, 2.0, 3.0 },
  { "dmic_eq3", 8000.0, 4.0, -10.0 },
}

local want_spk = nil   -- true: EQ on, false: flat
local want_dmic = nil
local current_spk_active = nil
local current_dmic_active = nil

local nodes_om = ObjectManager {
  Interest { type = "node",
    Constraint { "node.name", "c", "t305ca_speaker_eq", "t305ca_dmic_eq_in" } }
}

local function spk_params (on)
  local p = {}
  for _, ch in ipairs ({ "L", "R" }) do
    table.insert (p, "t305_hpf_" .. ch .. ":Freq"); table.insert (p, on and 74.0 or 10.0)
    for _, b in ipairs (SPK_EQ) do
      local n = "t305_" .. b[1] .. "_" .. ch
      table.insert (p, n .. ":Freq"); table.insert (p, b[2])
      table.insert (p, n .. ":Q");    table.insert (p, b[3])
      table.insert (p, n .. ":Gain"); table.insert (p, on and b[4] or 0.0)
    end
    table.insert (p, "t305_hshelf_" .. ch .. ":Gain"); table.insert (p, on and 3.52 or 0.0)
    table.insert (p, "t305_gain_" .. ch .. ":Gain 1"); table.insert (p, on and 1.5849 or 1.0)
  end
  return p
end

local function dmic_params (on)
  local p = {}
  for _, b in ipairs (DMIC_EQ) do
    table.insert (p, b[1] .. ":Freq"); table.insert (p, b[2])
    table.insert (p, b[1] .. ":Q");    table.insert (p, b[3])
    table.insert (p, b[1] .. ":Gain"); table.insert (p, on and b[4] or 0.0)
  end
  return p
end

local function push (node, params)
  local pod = Pod.Object { "Spa:Pod:Object:Param:Props", "Props",
                           params = Pod.Struct (params) }
  node:set_param ("Props", pod)
end

local function apply ()
  for n in nodes_om:iterate () do
    local name = n.properties["node.name"]
    if name == "t305ca_speaker_eq" and want_spk ~= nil then
      push (n, spk_params (want_spk))
    elseif name == "t305ca_dmic_eq_in" and want_dmic ~= nil then
      push (n, dmic_params (want_dmic))
    end
  end
end

local function update_for_device (device)
  if not device or not device.properties then return end
  if device.properties["device.name"] ~= "alsa_card.pci-0000_00_1f.3" then return end

  local spk_active, found_output = false, false
  local dmic_active, found_input = false, false
  for p in device:iterate_params ("Route") do
    local route = cutils.parseParam (p, "Route")
    if route and route.direction == "Output" then
      found_output = true
      if route.name == "analog-output-speaker" then spk_active = true end
    elseif route and route.direction == "Input" then
      found_input = true
      if route.name == "analog-input-internal-mic" or route.name == "analog-input-mic" then
        dmic_active = true
      end
    end
  end

  if found_output and spk_active ~= current_spk_active then
    current_spk_active = spk_active
    want_spk = spk_active
    log:info ("T305CA speaker EQ " .. (spk_active and "active" or "bypassed"))
  end
  if found_input and dmic_active ~= current_dmic_active then
    current_dmic_active = dmic_active
    want_dmic = dmic_active
    log:info ("T305CA DMIC EQ " .. (dmic_active and "active" or "bypassed"))
  end
  apply ()
end

nodes_om:connect ("object-added", function () apply () end)
nodes_om:activate ()

SimpleEventHook {
  name = "t305ca/speaker-dsp-update",
  interests = {
    EventInterest {
      Constraint { "event.type", "=", "device-added" },
      Constraint { "device.name", "=", "alsa_card.pci-0000_00_1f.3" },
    },
    EventInterest {
      Constraint { "event.type", "=", "device-params-changed" },
      Constraint { "event.subject.param-id", "c", "Route" },
    },
  },
  execute = function (event)
    update_for_device (event:get_subject ())
  end
}:register ()

SimpleEventHook {
  name = "t305ca/speaker-dsp-remove",
  interests = {
    EventInterest {
      Constraint { "event.type", "=", "device-removed" },
      Constraint { "device.name", "=", "alsa_card.pci-0000_00_1f.3" },
    },
  },
  execute = function (event)
    want_spk, want_dmic = nil, nil
    current_spk_active, current_dmic_active = nil, nil
  end
}:register ()
