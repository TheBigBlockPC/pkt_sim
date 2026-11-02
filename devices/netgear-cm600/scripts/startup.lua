-- ptdev v1 startup callback. No host APIs or filesystem access.
return function(device, hardware)
    local state = {powered = true, hostname = device.id, ports = {}}
    for _, port in ipairs(hardware.ports) do
        state.ports[port.id] = {admin_up = true}
    end
    return state
end
