cutils = require ("common-utils")
log = Log.open_topic ("s-node")

local graph_json = Conf.get_section_as_json ("t305ca.speaker-eq.graph")
local filter_module = nil
local current_spk_active = nil

local function update_dsp_for_device(device)
  if not device or not device.properties then
    return
  end
  if device.properties["device.name"] ~= "alsa_card.pci-0000_00_1f.3" then
    return
  end

  local spk_active = false
  local found_output = false
  for p in device:iterate_params ("Route") do
    local route = cutils.parseParam (p, "Route")
    if route and route.direction == "Output" then
      found_output = true
      if route.name == "analog-output-speaker" then
        spk_active = true
      end
    end
  end

  if not found_output or spk_active == current_spk_active then
    return
  end
  current_spk_active = spk_active

  if spk_active then
    if not filter_module and graph_json then
      filter_module = LocalModule ("libpipewire-module-filter-chain", graph_json:to_string (), {})
      log:info ("Loaded T305CA speaker EQ filter-chain")
    end
  else
    if filter_module then
      filter_module = nil
      log:info ("Unloaded T305CA speaker EQ filter-chain")
    end
  end
end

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
  execute = function(event)
    update_dsp_for_device(event:get_subject())
  end
}:register()

SimpleEventHook {
  name = "t305ca/speaker-dsp-remove",
  interests = {
    EventInterest {
      Constraint { "event.type", "=", "device-removed" },
      Constraint { "device.name", "=", "alsa_card.pci-0000_00_1f.3" },
    },
  },
  execute = function(event)
    filter_module = nil
    current_spk_active = nil
  end
}:register()
