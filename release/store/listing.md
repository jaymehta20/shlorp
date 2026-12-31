# In Google Play

What Google Play shows about Shlorp, and the answers to what it asks. The pictures next to
this file are made by `site/art/store.mjs`. Privacy policy:
https://getshlorp.vercel.app/privacy

## Name

Shlorp: shared clipboard

## Short description (80 characters at most)

Copy here, paste there. One clipboard for your phone, Mac and Windows PC.

## Description

Copy on one device, paste on all the others.

Shlorp puts what you copy on all your devices, straight over your own Wi-Fi. Text, links, code,
colours, pictures and any other files. For Android, Mac and Windows.

- What you copy on a computer is on your phone at once, ready to paste.
- From your phone it takes one tap: in quick settings, the text menu, the share sheet or the app.
- Your last copies are the same everywhere, also after a restart, and one tap brings one back.
- Send to all your devices, some of them, or just one.
- A link offers to open, a number to call. One button, and only when it's clear.
- Card numbers and keys show as dots, are not sent by themselves, and leave the list after ten minutes.
- A device that is away gets its copies when it's back.
- No Wi-Fi to share? Switch on Bluetooth, and text still gets to your Mac.
- Login codes from text messages, on your computer in two taps, without giving Shlorp your messages.

Set up once: compare six digits on two screens, and they know each other.

No account, no server, no ads. What you copy is encrypted and goes only to devices you connected
yourself. Copies that a password manager marks as secret are never sent.

You need the free app for Mac or Windows too, from getshlorp.vercel.app, or a second Android phone.

Shlorp is an alpha: it works, but expect a rough edge now and then.

## What it asks

- Type and category: app, Tools. Free. No ads. For 13 and older, not made for children.
- Sign in needed to review it: no. Tell the reviewer: "Shlorp connects two devices on the same Wi-Fi.
  Install it on two phones, open both, tap the other one and compare the numbers. No account."
- Data safety: nothing is collected and nothing is shared. Copies go straight between the person's
  own devices, encrypted, and never to us. Encrypted on the way: yes.
- Foreground service, `connectedDevice`: "Shlorp keeps a connection over Wi-Fi to the computers and
  phones the person has connected, so that something copied there can be pasted here at once. A
  notification shows it. When it is stopped, copies only arrive after opening the app." They want a
  short video: connect a computer, close the app, copy on the computer, paste on the phone.
- No permission for text messages is asked: login codes come through Google's SMS User Consent API.
- App signing: choose to use our own key (`android-play.jks`), not a new one of Google. Only then can Play
  update the app of somebody who got it from the website. **This cannot be changed afterwards.**

## Uploads by GitHub

Google trusts `main` of this repository, by its number, to act as an account that can only release to
testers. No key, so nothing to keep secret or to lose. Once, in https://shell.cloud.google.com:

```sh
(
set -e
P=shlorp-play-$RANDOM$RANDOM
# a new project only lets its owner do all of this after a few minutes
again() { for i in $(seq 20); do "$@" && return; sleep 15; done; exit 1; }
gcloud projects create $P --name="Shlorp Play"
gcloud services enable iam.googleapis.com iamcredentials.googleapis.com sts.googleapis.com androidpublisher.googleapis.com --project=$P
gcloud iam service-accounts create play-upload --display-name="Uploads to Google Play" --project=$P
again gcloud iam workload-identity-pools create github --location=global --project=$P
again gcloud iam workload-identity-pools providers create-oidc shlorp --location=global --workload-identity-pool=github --project=$P \
  --issuer-uri=https://token.actions.githubusercontent.com \
  --attribute-mapping="google.subject=assertion.sub,attribute.repository_id=assertion.repository_id" \
  --attribute-condition="assertion.repository_id == '1517941566' && assertion.ref == 'refs/heads/main'"
N=$(gcloud projects describe $P --format="value(projectNumber)")
POOL=projects/$N/locations/global/workloadIdentityPools/github
again gcloud iam service-accounts add-iam-policy-binding play-upload@$P.iam.gserviceaccount.com --project=$P \
  --role=roles/iam.workloadIdentityUser --member="principalSet://iam.googleapis.com/$POOL/attribute.repository_id/1517941566"
echo; echo "PLAY_PROVIDER $POOL/providers/shlorp"; echo "PLAY_ACCOUNT play-upload@$P.iam.gserviceaccount.com"
)
```

The last two lines are secrets GitHub needs. Then in Play Console, Users and permissions, invite
that account, for Shlorp only, with "Release apps to testing tracks".
