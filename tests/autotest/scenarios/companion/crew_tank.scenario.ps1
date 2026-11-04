# The user's game of 2026-10-26: at the start of Onslaught the level seats the
# host in his tank with a story soldier at its gun, seats full: the server gave
# the companion a tank of its own, it got straight out of it (seen, gone, seen
# again) and walked after the host. Now that gun is the companion's: the soldier
# gives it up. Here, fixture new:tank: the companion at the gun, no own tank, the
# soldier hidden; the host drives out of the rail tunnel, soldiers ahead: it hits
# them from there (the MG on the tank's turret, never tried with it before).
# Expected before: "spawned an extra US_tank for Companion", no seat: FAIL.
@{
    Name = "companion-crew-tank"
    Tags = @("companion", "vehicle", "combat")
    SummaryRu = "Натиск: компаньон сразу садится за пулемёт танка хоста вместо солдата, своего танка не получает, едет и стреляет"
    Session = @{ Fixture = "new:tank"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Crew = "AB1_player_start_tank_gunner"; Board = 180; Drive = 22; Fight = 40; MinHits = 3 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "the companion at the gun of the host's tank" {
            $in = Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') $P.Board
            Check ($null -ne $in) "the companion took the gunner's seat of the host's tank"
            Require ($null -ne $in) "the companion is at the gun"
            Check ((Count-Log host ([regex]::Escape($P.Crew) + ' makes room for the companion')) -ge 1) "the story soldier made room"
            Check ((Count-Log host 'spawned an extra .* for Companion') -eq 0) "no tank of its own"
            Check ((Count-Log host 'Companion gets out of') -eq 0) "it never got out of anything"
            $seat = Wait-Log companion ('in ' + $v + ': seat gunner \(gunner 1, driver 0, transition 0, gun 1\)') 20
            Check ($null -ne $seat) ("its own game has it seated at the gun: " + $(if ($seat) { $seat.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Pause-Game 5
            $mH = New-Mark
            Send-Game host ('#local e=System.GetEntityByName("' + $P.Crew + '"); System.LogAlways("[CHK] the soldier hidden "..tostring(e and e:IsHidden()).." in a vehicle "..tostring(e and e.actor and e.actor:GetLinkedVehicleId()))')
            $h = Wait-Log host '^\[CHK\] the soldier hidden (\S+) in a vehicle (\S+)' 10 $mH
            Check ($h -and $h.Match.Groups[1].Value -eq 'true') ($(if ($h) { $h.Text -replace '^\[CHK\] ', '' } else { 'no line' }))
        }
        Step "the host drives out of the tunnel, it stays at the gun" {
            $m = New-Mark
            Send-Game host "v_goliathMode 1"
            Send-Game host "coop_vehtest $($P.Drive)"
            Pause-Game ($P.Drive + 3)
            Check ((Count-Log host 'Companion left vehicle' $m) -eq 0) "still at the gun after the drive"
            Check ((Count-Log companion 'out of the world' $m) -eq 0) "never out of the world on the way"
        }
        Step "soldiers ahead: it hits them from the gun" {
            $mP = New-Mark
            Send-Game host ('#local c=System.GetEntityByName("' + $v + '"); local p=c:GetWorldPos(); local f=c:GetDirectionVector(1); local n=0; for _,e in ipairs(System.GetEntitiesInSphere(p,3000) or {}) do if n<5 and e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and AI and AI.Hostile(g_localActorId,e.id) and not e.actor:GetLinkedVehicleId() then if e:IsHidden() then e:Event_Enable() end; local t={x=p.x+f.x*(35+n*4)+(n-2)*5,y=p.y+f.y*(35+n*4),z=0}; t.z=System.GetTerrainElevation(t)+0.5; if t.z<p.z-6 then t.z=p.z+0.5 end; e:SetWorldPos(t); pcall(function() e.actor:SetMaxHealth(3000); e.actor:SetHealth(3000) end); n=n+1 end end; System.LogAlways("[CHK] soldiers placed: "..n)')
            $n = Wait-Log host '^\[CHK\] soldiers placed: (\d+)' 10 $mP
            Require ($n -and [int]$n.Match.Groups[1].Value -ge 1) ($(if ($n) { $n.Text -replace '^\[CHK\] ', '' } else { 'no soldiers' }))
            $m = New-Mark
            Pause-Game $P.Fight
            $hits = Count-Log host '\] HIT \S+ by Companion weapon=VehicleUSMachinegun' $m
            Check ($hits -ge $P.MinHits) "it hit them $hits times from the gun (at least $($P.MinHits))"
        }
    }
}
