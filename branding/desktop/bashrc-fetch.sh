# G4 Linux: show the PowerBook's details when a terminal window opens, with the
# narrow logo if the window hasn't room for the wide one.
if [[ $- == *i* ]] && [ -n "${DISPLAY:-}" ] && [ -z "${G4_FETCHED:-}" ] && command -v fastfetch >/dev/null; then
	export G4_FETCHED=1
	g4_greeting() {
		local d f key made= now model= revision= settings= logo=() kept=()
		[ "${COLUMNS:-80}" -ge 94 ] || logo=(--logo /usr/share/g4linux/g4-logo-narrow.txt)

		# Most lines need programs of their own (OpenSSL, GCC), a third of a second on a G4, and change only with
		# an update or on another Mac. So their answers are kept, for each person, in a copy of fastfetch's
		# settings. Whether they still hold is looked at here without starting anything. Uptime, memory, the
		# processor's clock and the like are asked for every time. A person's own settings are left as they are.
		local IFS=:
		for d in "${XDG_CONFIG_HOME:-$HOME/.config}" "$HOME/.config" "$HOME" ${XDG_CONFIG_DIRS:-} /etc/xdg; do
			for f in config.jsonc config.json5; do
				[ -e "$d/fastfetch/$f" ] && { settings=${d%/}/fastfetch/$f; break 2; }
			done
		done
		IFS=$' \t\n'
		if [ "$settings" != /etc/xdg/fastfetch/config.jsonc ] || [ ! -O "$HOME" ]; then
			fastfetch "${logo[@]}"
			return
		fi
		{ IFS= read -r -d '' model < /proc/device-tree/model; IFS= read -r revision < /etc/g4linux/revision; } 2>/dev/null
		key="${revision:-0} ${model:-a Mac}" f=${XDG_CACHE_HOME:-$HOME/.cache}/g4linux/greeting.jsonc
		printf -v now '%(%s)T' -1
		# The first line is "// TIME KEY", the last one closes the settings (a power cut can leave half a file).
		[ -O "$f" ] && mapfile -t kept < "$f" && [[ ${kept[0]} =~ ^//\ ([0-9]+)\ (.*)$ ]] &&
			[ "${BASH_REMATCH[2]}" = "$key" ] && [ "${kept[-1]}" = "}" ] && made=${BASH_REMATCH[1]}
		if [ -n "$made" ] && [ "$made" -le "$now" ]; then
			for d in "$settings" /usr/libexec/g4linux/fetch-info /usr/share/g4linux/models.txt /etc/os-release \
				 /var/db/pkg/dev-libs /var/db/pkg/sys-devel /etc/env.d/gcc /etc/ssl/openssl.cnf; do
				[ "$d" -nt "$f" ] && { made=; break; }
			done
			[ -n "$made" ] && fastfetch "${logo[@]}" -c "$f" && return
		fi
		fastfetch "${logo[@]}"
		(nice -n 19 /usr/libexec/g4linux/fetch-info keep "$f" "$key" > /dev/null 2>&1 < /dev/null &)
	}
	g4_greeting
	unset -f g4_greeting
fi
