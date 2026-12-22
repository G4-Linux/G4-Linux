# Each package built with this profile keeps what it was made from in the package database (G4_SOURCES, beside its
# ebuild): the checksum of each of its archives, and of the extra files that came with its ebuild. A ready-built
# package brings it along. scripts/tests/check-sources.sh compares G4 Linux's own with the sources as they are now.
post_src_unpack() {
	local a
	for a in ${A}; do
		echo "archive ${a} $(sha512sum < "${DISTDIR}/${a}" | cut -d' ' -f1)"
	done > "${T}/.g4-sources"
	if [[ -d ${FILESDIR} ]]; then
		echo "files $(cd "${FILESDIR}" && find . -type f ! -name '*.pyc' -print0 | LC_ALL=C sort -z | xargs -0 -r sha512sum | sha512sum | cut -d' ' -f1)" >> "${T}/.g4-sources"
	fi
	return 0
}
post_src_install() {
	[[ -s ${T}/.g4-sources ]] && cp "${T}/.g4-sources" "${PORTAGE_BUILDDIR}/build-info/G4_SOURCES"
	return 0
}
