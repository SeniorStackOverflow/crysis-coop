# Under the terrain over nothing (the user's game of 2026-10-26: 260 m down to the
# sea under the tank's tunnel, for as long as the host drove): nothing brought it
# back, the catch-ups do nothing while the leader sits in a full vehicle. Here,
# fixture new:rescue: its own game puts it 15 m under the terrain by the host.
# Expected before: it falls on: FAIL. Fixed: "out of the world", put by the host.
@{
    Name = "companion-under-terrain"
    Tags = @("companion", "sync", "regress")
    SummaryRu = "Компаньон оказался под землёй: через секунду-две сам возвращается к хосту"
    Session = @{ Fixture = "new:rescue"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Back = 6; Under = 15 }
    Body = {
        param($P)
        Step "its own game puts it under the terrain" {
            Send-Game host "coop_god 1"
            Pause-Game 8
            Send-Agent "fire hold" | Out-Null
            Start-Watch @()
            Pause-Game 1
            $script:m = New-Mark
            Send-Game companion ('#local n=System.GetEntityByName("Nomad"); local p=n:GetWorldPos(); local t={x=p.x+4,y=p.y+4,z=0}; t.z=System.GetTerrainElevation(t)-' + $P.Under + '; System.GetEntity(g_localActorId):SetWorldPos(t); System.LogAlways("[CHK] put under at z "..t.z)')
        }
        Step "it comes back up by itself" {
            $out = Wait-Log companion 'out of the world \(' $P.Back $script:m
            Check ($null -ne $out) ("it knew: " + $(if ($out) { $out.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            $put = Wait-Log host 'Companion fell out of the world: put back' 5 $script:m
            Check ($null -ne $put) ("the host's game put it back: " + $(if ($put) { $put.Text -replace '^\[CoopAgent\] ', '' } else { 'no such line' }))
            Pause-Game 4
            Stop-Watch
            $mE = New-Mark
            Send-Game host '#local c=System.GetEntityByName("Companion"); local p=c:GetWorldPos(); System.LogAlways(string.format("[CHK] it is at z %.1f, the terrain %.1f, hp %d",p.z,System.GetTerrainElevation(p),c.actor:GetHealth()))'
            $e = Wait-Log host '^\[CHK\] it is at z (-?[\d.]+), the terrain (-?[\d.]+), hp (-?\d+)' 10 $mE
            Require ($null -ne $e) "where it is"
            $dz = [double]$e.Match.Groups[1].Value - [double]$e.Match.Groups[2].Value
            Check ($dz -ge -1.0) ("on the ground at the end: {0}" -f ($e.Text -replace '^\[CHK\] ', ''))
            Check ((Count-Log host '^\[Coop\] (DAMAGE|HIT) player Companion by Companion ' $script:m) -eq 0) "no fall damage from it"
        }
        Send-Agent "fire on" | Out-Null
    }
}
