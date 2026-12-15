local player,started
local function log(s) outputServerLog("[flight] "..s) end
addEvent("route:log",true)
addEventHandler("route:log",resourceRoot,function(s)
    if source~=resourceRoot or not client or type(s)~="string" or #s>2500 or s:find("[\r\n]") then return end
    if s=="joined" then
        player=client
        started=false
        spawnPlayer(client,1481,-1740,15)
        setElementFrozen(client,true)
        fadeCamera(client,true)
        setCameraMatrix(client,1481,-1760,110,1510,-1630,15)
    end
    if client==player then log(s) end
end)
setTimer(function()
    if player and not started and isElement(player) and fileExists("fly.flag") then
        started=true
        triggerClientEvent(player,"route:arm",resourceRoot)
    end
end,150,0)
addEventHandler("onPlayerQuit",root,function() if source==player then player=nil end end)
setTime(12,0)
setMinuteDuration(60000)
setWeather(0)
log("online")
