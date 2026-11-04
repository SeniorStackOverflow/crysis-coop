# As the user's game of 2026-11-01 itself: no -devmode, Continue from a checkpoint with a tank made during
# play in it (fixture tankextra1101), the companion starts with the host's level. On CD3E38D1 it never
# gets in (the session fails after 300 s). -devmode changes joins: there e_time_of_day_speed goes over
# the network, here it never changes (261101-152604).
@{
    Name = "join-user-way"
    Tags = @("companion", "join", "load", "regress")
    SummaryRu = "Как в игре пользователя: без -devmode, «Продолжить» с танком, появившимся во время игры: компаньон входит"
    Session = @{ Fixture = "save:tankextra1101"; Campaign = "4c49192a7bb2742d"; Companion = $true; NoDevMode = $true; ReadyCommands = @("coop_god 1") }
    Params = @{ Stay = 30 }
    Body = {
        param($P)
        Step "it is in, at its first start, and it stays" {
            $m = New-Mark
            Check ((Count-Log companion 'Failed ReconfigureObject') -eq 0) "no broken stream"
            Check ((Count-Log companion 'cause=25') -eq 0) "no connect cut by its own flag"
            Check ((Count-Log host 'AI companion started') -eq 1) "its first game got in"
            Check ((Count-Log host 'told the host: AI companion cannot join') -eq 0) "the host was told nothing bad"
            Pause-Game $P.Stay
            Check ((Count-Log companion 'Disconnect ' $m) -eq 0) "it stays in"
        }
    }
}
