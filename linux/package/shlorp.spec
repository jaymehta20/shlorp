Name: shlorp
Version: @version@
Release: 1
Summary: Copy here, paste there
License: MIT AND OFL-1.1
URL: https://getshlorp.vercel.app
# the other libraries are found in the program itself
Requires: avahi, libcurl.so.4()(64bit)

%description
What you copy on one device can be pasted on all your others, straight over your Wi-Fi and without
an account.

%install
cp -a %{tree}/. %{buildroot}

%files
/usr/bin/shlorp
/usr/share/applications/app.shlorp.desktop
/usr/share/icons/hicolor/scalable/apps/app.shlorp.svg
/usr/share/doc/shlorp
