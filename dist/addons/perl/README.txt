upkg-perl: Perl 5.42.3 for UP-Term

Contents: bin/perl (a static build with no module tree).
Licence: Artistic-1.0-Perl OR GPL-1.0-or-later; see LICENSES.txt.

Needs up-term.lha installed first (version 1.0 or newer); these files were part of it before the
slim base. It installs them at the same paths in UP-Term: (bin, share, licenses): no new drawer, no
change of the path. In an UP-Term window, in vsh:
  perl -v

Install: run Install (Installer) or, with upkg, install upkg-perl. Uninstall takes the package out
again; the UP-Term Uninstall runs it first.
