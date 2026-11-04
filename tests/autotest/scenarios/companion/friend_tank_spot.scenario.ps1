# A friend (not the companion) who joins while the host sits in his full tank gets
# a tank of his own. Blind at +12,+12 by the host's tank in the rail tunnel it stood
# outside the tunnel's walls, over nothing: it fell with him to the sea under the
# map (the user's game of 2026-10-26). Here, fixture new:tank with no companion: a
# tank at the old place (it must fall: the proof of why), and one at the place
# CoopVehicleSpot finds (it must stand by the host's). Expected before: no such spot.
@{
    Name = "companion-friend-tank-spot"
    Tags = @("vehicle", "regress")
    SummaryRu = "Танк для друга в туннеле ставится рядом с танком хоста, а не за стеной в пустоте (старое место: танк падает)"
    Session = @{ Fixture = "new:tank"; Companion = $false; ReadyCommands = @("coop_god 1") }
    Params = @{ Vehicle = "AB1_player_start_tank"; Settle = 6; Near = 3.0; Fell = 20.0 }
    Body = {
        param($P)
        $v = $P.Vehicle
        Step "a tank at the old place falls" {
            Require ($null -ne (Wait-Log host "Nomad entered vehicle $v" 120)) "the host is in his tank"
            Pause-Game 8
            $m = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $v + '"); local p=v:GetWorldPos(); ATa=v:GetWorldAngles(g_Vectors.temp_v2); ATold=g_gameRules:CoopSpawnVehicleCopy("US_tank",{x=p.x+12,y=p.y+12,z=p.z+2},{x=ATa.x,y=ATa.y,z=ATa.z},g_localActor); AThostZ=p.z; System.LogAlways("[CHK] old place spawned at z "..p.z)')
            Require ($null -ne (Wait-Log host '^\[CHK\] old place spawned' 10 $m)) "spawned at the old place"
            Pause-Game $P.Settle
            $m2 = New-Mark
            Send-Game host '#local z=ATold:GetWorldPos().z; System.LogAlways(string.format("[CHK] the old place: z %.1f, %.1f under the host''s tank",z,AThostZ-z)); System.RemoveEntity(ATold.id)'
            $o = Wait-Log host '^\[CHK\] the old place: z (-?[\d.]+), (-?[\d.]+) under' 10 $m2
            Require ($null -ne $o) "the old place's tank measured"
            Check ([double]$o.Match.Groups[2].Value -ge $P.Fell) ($o.Text -replace '^\[CHK\] ', '')
        }
        Step "a tank at the checked place stands by the host's" {
            $m = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $v + '"); local p=v:GetWorldPos(); AThostZ=p.z; local s=g_gameRules:CoopVehicleSpot(v); if s then ATa=v:GetWorldAngles(g_Vectors.temp_v2); ATnew=g_gameRules:CoopSpawnVehicleCopy("US_tank",s,{x=ATa.x,y=ATa.y,z=ATa.z},g_localActor); System.LogAlways(string.format("[CHK] the spot %.1f %.1f %.1f, the host at %.1f %.1f %.1f",s.x,s.y,s.z,p.x,p.y,p.z)) else System.LogAlways("[CHK] no spot") end')
            $s = Wait-Log host '^\[CHK\] (the spot|no spot)' 10 $m
            Require ($null -ne $s) "the spot was asked for"
            Check ($s.Text -match 'the spot') ($s.Text -replace '^\[CHK\] ', '')
            Require ($s.Text -match 'the spot') "a spot found"
            Pause-Game $P.Settle
            $m2 = New-Mark
            Send-Game host ('#local z=ATnew:GetWorldPos().z; local v=System.GetEntityByName("' + $v + '"); local mn,mx=v:GetLocalBBox(); System.LogAlways(string.format("[CHK] the new place: z %.1f, %.1f under the host''s tank, %.1f m from it, its own length %.1f",z,AThostZ-z,ATnew:GetDistance(v.id),mx.y-mn.y))')
            $n = Wait-Log host '^\[CHK\] the new place: z (-?[\d.]+), (-?[\d.]+) under' 10 $m2
            Require ($null -ne $n) "the new place's tank measured"
            Check ([Math]::Abs([double]$n.Match.Groups[2].Value) -le $P.Near) ($n.Text -replace '^\[CHK\] ', '')
            $off = [regex]::Match($n.Text, '([\d.]+) m from it, its own length ([\d.]+)')
            Check ($off.Success -and [double]$off.Groups[1].Value -ge [double]$off.Groups[2].Value) "clear of the host's tank: a tank's length off (the barrel over his deck before)"
        }
        Step "a low car where that place was: another place" {
            $m = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $v + '"); local s=ATnew:GetWorldPos(); ATfirst={x=s.x,y=s.y,z=s.z}; System.RemoveEntity(ATnew.id); ATcar=System.SpawnEntity({class="Civ_car1",name="ATcar",position={x=s.x,y=s.y,z=s.z+0.5},orientation={x=0,y=1,z=0}}); local mn,mx=ATcar:GetLocalBBox(); System.LogAlways(string.format("[CHK] a car %.1f m high there",mx.z-mn.z))')
            $c = Wait-Log host '^\[CHK\] a car ([\d.]+) m high' 10 $m
            Require ($null -ne $c) "the car is there"
            Pause-Game 3
            $m2 = New-Mark
            Send-Game host ('#local v=System.GetEntityByName("' + $v + '"); local s=g_gameRules:CoopVehicleSpot(v); if s then System.LogAlways(string.format("[CHK] now the spot %.1f m from there",math.sqrt((s.x-ATfirst.x)^2+(s.y-ATfirst.y)^2))) else System.LogAlways("[CHK] now no spot") end')
            $s2 = Wait-Log host '^\[CHK\] now (the spot ([\d.]+) m from there|no spot)' 10 $m2
            Require ($null -ne $s2) "asked again"
            Check ($s2.Text -match 'no spot' -or [double]$s2.Match.Groups[2].Value -ge 3.0) ($s2.Text -replace '^\[CHK\] ', '')
        }
    }
}
