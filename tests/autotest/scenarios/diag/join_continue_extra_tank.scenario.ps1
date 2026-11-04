# As the user's game of 2026-11-01 itself: Continue from a checkpoint with a tank made during play
# in it (fixture tankextra1101, made by companion-join-save-extra-tank in run 261101-090911, as
# US_tank_coop_1 of the old build was in their Tank_01), the companion starts with the host's level.
# A: 261101-091413, CD3E38D1: "Failed ReconfigureObject 1", not in within 300 s (the session fails then).
@{
    Name = "companion-join-continue-extra-tank"
    Tags = @("companion", "join", "load", "regress")
    SummaryRu = "Продолжение кампании из сохранения с танком, появившимся во время игры: компаньон заходит сразу"
    Session = @{ Fixture = "save:tankextra1101"; Campaign = "4c49192a7bb2742d"; Companion = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Extra = "US_tank_coop_1"; Stay = 25 }
    Body = {
        param($P)
        Step "it is in, at its first start, and the empty copy is gone" {
            $m = New-Mark
            Check ((Count-Log companion 'Failed ReconfigureObject') -eq 0) "no broken stream"
            Check ((Count-Log host 'AI companion started') -eq 1) "its first game got in"
            Check ($null -ne (Find-Log host ('saved game loaded: ' + $P.Extra + ', made during play, nobody in it: taken away'))) "the copy nobody sits in is taken away"
            $b = Find-Log host '^\[CoopAI\] saved game loaded: (\d+) armed vehicles'
            Check ($b -and $b.Match.Groups[1].Value -eq '51') ("only the level's own bound again: " + $(if ($b) { $b.Text } else { "no line" }))
            Pause-Game $P.Stay
            $mE = New-Mark
            $what = '#System.LogAlways("[CHK] the copy here "..tostring(System.GetEntityByName("' + $P.Extra + '")~=nil))'
            Send-Game companion $what
            Send-Game host $what
            $c = Wait-Log companion '^\[CHK\] the copy here (\S+)' 10 $mE
            $h = Wait-Log host '^\[CHK\] the copy here (\S+)' 10 $mE
            Check ($c -and $c.Match.Groups[1].Value -eq 'false') "not in its game"
            Check ($h -and $h.Match.Groups[1].Value -eq 'false') "not in the host's game"
            Check ((Count-Log companion 'Disconnect ' $m) -eq 0) "it stays in"
        }
    }
}
