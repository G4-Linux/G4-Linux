# G4 Linux: openMSX's first screen offers the MSX Games (the msx-games package), when it starts
# on C-BIOS with nothing to run. A menu pauses the MSX, so it never opens over a game, a disk,
# a tape or a script somebody started. Esc closes the list.
namespace eval g4_msx_games {
	variable dir /usr/share/msx-games

	proc games {} {
		variable dir
		set games [list]
		if {[catch {open $dir/games.list r} f]} {return $games}
		fconfigure $f -encoding utf-8
		foreach line [split [read $f] "\n"] {
			lassign [split $line "|"] folder title rom mapper
			if {[string match "#*" $line] || $rom eq ""} continue
			if {[file exists $dir/$folder/$rom]} {
				lappend games [list $title $dir/$folder/$rom $mapper]
			}
		}
		close $f
		return $games
	}

	proc play {rom mapper} {
		osd_menu::main_menu_close
		if {$mapper eq ""} {carta $rom} else {carta $rom -romtype $mapper}
		reset
	}

	# Anything on the command line but these is something to run: a file, a slot, a script...
	proc started_with_something {} {
		if {[catch {open /proc/self/cmdline rb} f]} {return true}
		set args [lrange [split [string trimright [read $f] "\0"] "\0"] 1 end]
		close $f
		foreach {option value} $args {
			if {$option ni {-machine -setting -control}} {return true}
		}
		return false
	}

	# Something may have been put in since the start, too.
	proc something_in {} {
		foreach slot {carta cartb cartc cartd diska diskb hda hdb cda cassetteplayer laserdiscplayer} {
			if {![catch {lindex [$slot] 1} medium] && $medium ne ""} {return true}
		}
		return false
	}

	proc offer {} {
		if {![string match "C-BIOS*" [machine_info config_name]]} return
		if {[started_with_something] || [something_in]} return
		if {[info exists ::osd_menu::menulevels] && $::osd_menu::menulevels > 0} return
		set games [games]
		if {[llength $games] == 0} return
		set items [list {text "MSX Games" font-size 11 post-spacing 6 selectable false}]
		foreach game $games {
			lassign $game title rom mapper
			lappend items [list text $title \
				actions [list A [list g4_msx_games::play $rom $mapper]]]
		}
		lappend items {text "Something else..." pre-spacing 4 actions {A {osd_menu::main_menu_close; osd_menu::main_menu_open}}}
		osd_menu::do_menu_open [dict create items $items width 200 \
			bg-color 0x000000d0 text-color 0xffffffff font-size 11 border-size 4]
	}

	after realtime 3 {catch {g4_msx_games::offer}}
}
