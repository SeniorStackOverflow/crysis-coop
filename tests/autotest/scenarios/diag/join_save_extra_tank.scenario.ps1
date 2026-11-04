# The user's game of 2026-11-01: a checkpoint saved with a tank made during play (US_tank_coop_1,
# the old build's tank for the companion) in it: on a load every armed vehicle was bound again as a
# static object, part of the level file; a joining client has no such object: "Failed ReconfigureObject 1"
# (A: 261101-090911, CD3E38D1). Here such a copy by the mod's own function and another tank made during
# play, a save, a load, then the companion joins. The copy nobody sits in goes at the load, the other
# stays a dynamic object, and it must still follow the host's game: moved by the host, in both games.
@{
    Name = "companion-join-save-extra-tank"
    Tags = @("companion", "join", "load", "regress")
    SummaryRu = "Сохранение с танками, появившимися во время игры: после загрузки компаньон всё равно заходит, с первого запуска"
    Session = @{ Fixture = "new:tank"; Companion = "late"; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Join = 200; Other = "US_tank_other" }
    Body = {
        param($P)
        Step "two tanks made during play, a save, a load" {
            Require ($null -ne (Wait-Log host ('Nomad entered vehicle ' + $P.Vehicle) 240)) "the host is in his tank"
            Pause-Game 3
            $m = New-Mark
            Send-Game host ('#local t=System.GetEntityByName("' + $P.Vehicle + '"); local s=g_gameRules:CoopVehicleSpot(t); local v=s and System.SpawnEntity({class="US_tank",name="' + $P.Other + '",position=s,orientation={x=0,y=1,z=0}}); System.LogAlways("[CHK] other "..tostring(v and v:GetName()))')
            $o = Wait-Log host '^\[CHK\] other (\S+)' 10 $m
            Require ($o -and $o.Match.Groups[1].Value -ne 'nil') "a tank was made: $(if ($o) { $o.Text })"
            Pause-Game 3
            $m = New-Mark
            Send-Game host ('#local h=System.GetEntity(g_localActorId); local t=System.GetEntityByName("' + $P.Vehicle + '"); local s=g_gameRules:CoopVehicleSpot(t); local v=s and g_gameRules:CoopSpawnVehicleCopy("US_tank",s,t:GetWorldAngles(),h); System.LogAlways("[CHK] extra "..tostring(v and v:GetName()))')
            $x = Wait-Log host '^\[CHK\] extra (\S+)' 10 $m
            Require ($x -and $x.Match.Groups[1].Value -ne 'nil') "a copy was made: $(if ($x) { $x.Text })"
            $script:copy = $x.Match.Groups[1].Value
            Pause-Game 5
            $mS = New-Mark
            Send-Game host "coop_save"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] checkpoint manual saved' 30 $mS)) "saved"
            Pause-Game 3
            $mL = New-Mark
            Send-Game host "coop_god 1", "coop_load"
            Require ($null -ne (Wait-Log host '^\[CoopSave\] progress loaded' 120 $mL)) "loaded"
            $b = Find-Log host '^\[CoopAI\] saved game loaded: (\d+) armed vehicles' $mL
            Check ($b -and $b.Match.Groups[1].Value -eq '51') ("only the level's own bound again: " + $(if ($b) { $b.Text } else { "no line" }))
            Check ($null -ne (Find-Log host ('saved game loaded: ' + $script:copy + ', made during play, nobody in it: taken away') $mL)) "the copy nobody sits in is taken away"
            Pause-Game 2
        }
        Step "the companion joins, at its first start" {
            $m = New-Mark
            Send-Game host "coop_companion 1"
            $j = Wait-Log host 'renamed to (\$\d)?Companion' $P.Join $m
            Check ((Count-Log companion 'Failed ReconfigureObject') -eq 0) "no broken stream"
            Check ($null -ne $j) ("the companion came into the game: " + $(if ($j) { "yes" } else { "no, in $($P.Join) s" }))
            Check ((Count-Log host 'AI companion started' $m) -eq 1) ("its first game got in ({0} starts)" -f (Count-Log host 'AI companion started' $m))
            Check ((Count-Log host 'spawned an extra' $m) -eq 0) "no tank of its own"
            if ($j) {
                Pause-Game 10
                $mIn = New-Mark
                $what = '#local a=System.GetEntityByName("' + $script:copy + '"); local v=System.GetEntityByName("' + $P.Other + '"); local p=v and v:GetWorldPos(); System.LogAlways(string.format("[CHK] tanks: copy %s, other %s %.1f %.1f %.1f vehicle %s mass %s", tostring(a~=nil), tostring(v~=nil), p and p.x or 0, p and p.y or 0, p and p.z or 0, tostring(v and v.vehicle~=nil), tostring(v and v.GetMass and v:GetMass())))'
                Send-Game host $what
                Send-Game companion $what
                $rx = '^\[CHK\] tanks: copy (\S+), other (\S+) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) vehicle (\S+) mass (\S+)'
                $h = Wait-Log host $rx 10 $mIn
                $c = Wait-Log companion $rx 10 $mIn
                Require ($h -and $c) "both games answered"
                Check $true ("host: " + ($h.Text -replace '^\[CHK\] ', ''))
                Check $true ("companion: " + ($c.Text -replace '^\[CHK\] ', ''))
                Check ($h.Match.Groups[1].Value -eq 'false' -and $c.Match.Groups[1].Value -eq 'false') "the copy is gone in both games"
                Check ($h.Match.Groups[2].Value -eq 'true' -and $c.Match.Groups[2].Value -eq 'true') "the other tank is in both games"
                $dx = [double]$h.Match.Groups[3].Value - [double]$c.Match.Groups[3].Value
                $dy = [double]$h.Match.Groups[4].Value - [double]$c.Match.Groups[4].Value
                $dz = [double]$h.Match.Groups[5].Value - [double]$c.Match.Groups[5].Value
                Check ([Math]::Sqrt($dx * $dx + $dy * $dy + $dz * $dz) -lt 3.0) ("in the same place: {0:N1} {1:N1} {2:N1} apart" -f $dx, $dy, $dz)
                Check ($c.Match.Groups[6].Value -eq 'true' -and $c.Match.Groups[7].Value -ne 'nil' -and $c.Match.Groups[7].Value -ne '0') "its copy is a vehicle with physics"
                $mMove = New-Mark
                Send-Game host ('#local v=System.GetEntityByName("' + $P.Other + '"); local p=v:GetWorldPos(); v:SetWorldPos({x=p.x-6,y=p.y,z=p.z+1}); v:AwakePhysics(1)')
                Pause-Game 6
                Send-Game host $what
                Send-Game companion $what
                $h2 = Wait-Log host $rx 10 $mMove
                $c2 = Wait-Log companion $rx 10 $mMove
                Check ($h2 -and $c2) "both games answered after the move"
                if ($h2 -and $c2) {
                    $mx = [double]$h2.Match.Groups[3].Value - [double]$c2.Match.Groups[3].Value
                    $my = [double]$h2.Match.Groups[4].Value - [double]$c2.Match.Groups[4].Value
                    Check ([Math]::Abs([double]$h2.Match.Groups[3].Value - [double]$h.Match.Groups[3].Value) -gt 3.0) ("the host moved it: x {0} -> {1}" -f $h.Match.Groups[3].Value, $h2.Match.Groups[3].Value)
                    Check ([Math]::Sqrt($mx * $mx + $my * $my) -lt 3.0) ("moved by the host, the same in its game: {0:N1} {1:N1} apart" -f $mx, $my)
                }
                Check ((Count-Log companion 'Disconnect ' $mIn) -eq 0) "it stays in"
            }
        }
    }
}
