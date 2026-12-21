-- port, placeUrl, placeId and baseUrl are supplied by the validated job envelope.
local sleepTime = 10
if placeUrl and placeUrl ~= "" then
    print("Loading place")
    game:Load(placeUrl)
    print("Place loaded")
end
local ns = game:service("NetworkServer")
local players = game:service("Players")

local function waitForChild(parent, name)
    while true do
        local child = parent:findFirstChild(name)
        if child then return child end
        parent.ChildAdded:wait()
    end
end

local function getKillerOfHumanoidIfStillInGame(humanoid)
    local tag = humanoid:findFirstChild("creator")
    local killer = tag and tag.Value
    if killer and killer.Parent == players then return killer end
end

local function stat(kind, user, other)
    game:httpGet(baseUrl .. "/Game/Statistics.ashx?TypeID=" .. kind ..
        "&UserID=" .. user .. "&AssociatedUserID=" .. other .. "&AssociatedPlaceID=" .. placeId)
end

local function onDied(victim, humanoid)
    local killer = getKillerOfHumanoidIfStillInGame(humanoid)
    local victorId = 0
    if killer then
        victorId = killer.userId
        print("STAT: kill by " .. victorId .. " of " .. victim.userId)
        if not pcall(stat, 15, victorId, victim.userId) then print("Kill statistics failed") end
    end
    print("STAT: death of " .. victim.userId .. " by " .. victorId)
    if not pcall(stat, 16, victim.userId, victorId) then print("Death statistics failed") end
end

-- Subscribe once per player and once per character, even during delayed loads.
local function playerAdded(player)
    print("Player " .. player.userId .. " added")
    local previous
    local function monitor()
        local character = player.Character
        if not character or character == previous then return end
        previous = character
        local humanoid = waitForChild(character, "Humanoid")
        if character ~= player.Character then return end
        humanoid.Died:connect(function()
            wait(5)
            if player.Parent == players and (not player.Character or player.Character == character) then
                player:LoadCharacter()
            end
        end)
        humanoid.Died:connect(function() onDied(player, humanoid) end)
    end
    player.Changed:connect(function(name)
        if name == "Character" then monitor() end
    end)
    monitor()
end

players.PlayerAdded:connect(playerAdded)
print("Starting NetworkServer on port " .. port)
ns:start(port, sleepTime)
game:service("RunService"):run()
print("RunService started")
