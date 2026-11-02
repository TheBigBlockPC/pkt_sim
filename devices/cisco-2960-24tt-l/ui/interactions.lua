-- Returns changes to this instance; the host applies them transactionally.
return function(state, action, device, hardware, target)
    if action == "power-toggle" then
        state.powered = not state.powered
    elseif action == "reset" then
        state.powered = true
        for _, port in ipairs(hardware.ports) do
            state.ports[port.id].admin_up = true
        end
    elseif action == "port-toggle" then
        if not state.powered or not state.ports[target] then
            return false, "Port is unavailable"
        end
        state.ports[target].admin_up = not state.ports[target].admin_up
    else
        return false, "Unknown action"
    end
    return true
end
