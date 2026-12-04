cutils = require ("common-utils")
log = Log.open_topic ("s-node")

local spk_graph_json = Conf.get_section_as_json ("t305ca.speaker-eq.graph")
local dmic_graph_json = Conf.get_section_as_json ("t305ca.dmic-eq.graph")
local spk_filter_module = nil
local dmic_filter_module = nil
local current_spk_active = nil
local current_dmic_active = nil

local function update_dsp_for_device(device)
  if not device or not device.properties then
    return
  end
  if device.properties["device.name"] ~= "alsa_card.pci-0000_00_1f.3" then
    return
  end

  local spk_active = false
  local found_output = false
  local dmic_active = false
  local found_input = false

  for p in device:iterate_params ("Route") do
    local route = cutils.parseParam (p, "Route")
    if route and route.direction == "Output" then
      found_output = true
      if route.name == "analog-output-speaker" then
        spk_active = true
      end
    elseif route and route.direction == "Input" then
      found_input = true
      if route.name == "analog-input-internal-mic" or route.name == "analog-input-mic" then
        dmic_active = true
      end
    end
  end

  if found_output and spk_active ~= current_spk_active then
    current_spk_active = spk_active
    if spk_active then
      if not spk_filter_module and spk_graph_json then
        spk_filter_module = LocalModule ("libpipewire-module-filter-chain", spk_graph_json:to_string (), {})
        log:info ("Loaded T305CA speaker EQ filter-chain")
      end
    else
      if spk_filter_module then
        spk_filter_module = nil
        log:info ("Unloaded T305CA speaker EQ filter-chain")
      end
    end
  end

  if found_input and dmic_active ~= current_dmic_active then
    current_dmic_active = dmic_active
    if dmic_active then
      if not dmic_filter_module and dmic_graph_json then
        dmic_filter_module = LocalModule ("libpipewire-module-filter-chain", dmic_graph_json:to_string (), {})
        log:info ("Loaded T305CA DMIC EQ filter-chain")
      end
    else
      if dmic_filter_module then
        dmic_filter_module = nil
        log:info ("Unloaded T305CA DMIC EQ filter-chain")
      end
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
    spk_filter_module = nil
    dmic_filter_module = nil
    current_spk_active = nil
    current_dmic_active = nil
  end
}:register()
