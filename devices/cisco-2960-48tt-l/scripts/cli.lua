-- Read-only educational CLI; this is not vendor firmware or an IOS emulator.
return function(state, line, device, hardware)
    if not state.powered then return "Device is powered off." end
    local command = string.lower(string.trim(line))
    if command == "help" or command == "?" then
        return "help | show version | show interfaces status"
    elseif command == "show version" then
        return device.manufacturer .. " " .. device.model .. " (Packet Atlas descriptor)"
    elseif command == "show interfaces status" then
        local rows = {"Port  Medium  Administrative state"}
        for _, port in ipairs(hardware.ports) do
            rows[#rows + 1] = port.id .. "  " .. port.medium .. "  " ..
                (state.ports[port.id].admin_up and "up" or "down")
        end
        return table.concat(rows, "\n")
    end
    return "Unsupported command. Type help."
end
