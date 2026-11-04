# Ascension: the level seats the host as the pilot of the VTOL and a story pilot
# at its Avenger cannon. That gun is the companion's now (see companion-crew-tank):
# it is on foot on the ground when the VTOL comes, far under it: put next to it
# in the air and in, the host's flight not thrown. Then the host flies on.
@{
    Name = "companion-crew-vtol"
    Tags = @("companion", "vehicle")
    SummaryRu = "Вознесение: компаньон садится стрелком в VTOL хоста вместо пилота-солдата, не падает и не сбивает полёт"
    Session = @{ Fixture = "new:ascension"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "Player_VTOL"; Crew = "AB1_Player_VTOL_Squad7"; Board = 240; Fly = 8 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "the host flies, the companion takes the gun" {
            Require ($null -ne (Wait-Log host "Nomad entered vehicle $v" $P.Board)) "the host is in the VTOL"
            $in = Wait-Log host ('Companion entered vehicle ' + $v + ' seat gunner') 90
            Check ($null -ne $in) "the companion took the VTOL's gun"
            Require ($null -ne $in) "the companion is at the gun"
            Check ((Count-Log host ([regex]::Escape($P.Crew) + ' makes room for the companion')) -ge 1) "the story's pilot made room"
            Check ((Count-Log host 'spawned an extra .* for Companion') -eq 0) "no VTOL of its own"
            Check ((Count-Log host 'DAMAGE player Companion by Companion') -eq 0) "no fall hurt it"
            $seat = Wait-Log companion ('in ' + $v + ': seat gunner \(gunner 1, driver 0, transition 0, gun 1\)') 20
            Check ($null -ne $seat) ("its own game has it seated at the gun: " + $(if ($seat) { $seat.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
        }
        Step "the host flies on, it stays" {
            $m = New-Mark
            Send-Game host "v_goliathMode 1"
            Send-Game host "coop_vehtest $($P.Fly)"
            Pause-Game ($P.Fly + 3)
            Check ((Count-Log host 'Companion left vehicle' $m) -eq 0) "still at the gun after the flight"
            Check ((Count-Log companion 'out of the world' $m) -eq 0) "never out of the world"
        }
        Step "enemies ahead: it fires the VTOL's gun" {
            $mP = New-Mark
            Send-Game host ('#local c=System.GetEntityByName("' + $v + '"); local p=c:GetWorldPos(); local f=c:GetDirectionVector(1); local g=System.GetTerrainElevation(p); c:SetWorldPos({x=p.x,y=p.y,z=g+35}); p=c:GetWorldPos(); local n=0; for _,e in ipairs(System.GetEntitiesInSphere(p,4000) or {}) do if n<5 and e.actor and not e.actor:IsPlayer() and e.actor:GetHealth()>0 and AI and AI.Hostile(g_localActorId,e.id) and not e.actor:GetLinkedVehicleId() then if e:IsHidden() then e:Event_Enable() end; local t={x=p.x+f.x*(35+n*5)+(n-2)*6,y=p.y+f.y*(35+n*5),z=0}; t.z=System.GetTerrainElevation(t)+0.5; e:SetWorldPos(t); pcall(function() e.actor:SetMaxHealth(3000); e.actor:SetHealth(3000) end); n=n+1 end end; System.LogAlways("[CHK] enemies placed: "..n)')
            $n = Wait-Log host '^\[CHK\] enemies placed: (\d+)' 10 $mP
            Require ($n -and [int]$n.Match.Groups[1].Value -ge 1) ($(if ($n) { $n.Text -replace '^\[CHK\] ', '' } else { 'no enemies' }))
            $m = New-Mark
            Pause-Game 40
            $hits = Count-Log host '\] HIT \S+ by Companion weapon=(AvengerCannon|\S*Avenger\S*)' $m
            $any = Count-Log host '\] HIT \S+ by Companion weapon=' $m
            $aim = Find-Log companion 'gun aim at .*seat state (\d+)' $m -Last
            Check $true ("its aim: " + $(if ($aim) { $aim.Text -replace '^\[CoopAgent\] ', '' } else { 'no line' }))
            Check ($hits -ge 3) "it hit them $hits times from the Avenger cannon, $any in all (at least 3)"
        }
    }
}
