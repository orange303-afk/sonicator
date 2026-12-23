# Privacy

Sonicator works locally without an account. Network features are described below.

## Local scan diagnostics

The Issues list is held in memory. A possible decoder stall writes the time, stage and full
file path to a separate rotating `scan-stalls.log` beside the main log. This file stays on the
computer and is excluded from automatic reports and prefilled issue drafts.

## Optional automatic crash reporting

The standalone app offers a separate switch under Settings → About → Report, off by default.
When enabled, the next launch sends the last pending crash summary to
`https://sonicator-crashes.orange303.workers.dev/v1/crash`. The version, OS family, exception or signal code
and a 16-character fingerprint are public on GitHub Issues. The fingerprint is computed locally
from the crash location or stack. No raw stack, log, paths, audio, account or installation ID
is sent. Cloudflare sees the network address for rate limiting. The Worker queues summaries in a separate private bucket for GitHub Actions to process.
It stores the grouping key and issue number separately from training records. Repeated reports can add a comment to
the same issue. Turning the switch off stops subsequent attempts. It does not remove public issues.
A failed attempt leaves the local marker for a later launch. A new crash can replace that marker.

## Reports you send yourself

After interrupted shutdown, the standalone can show a locally captured excerpt of the previous
log. Review and edit the excerpt before opening the GitHub draft. The draft button includes the
reviewed excerpt in the browser request. Dismissing the dialog sends nothing.

Settings → Report opens a prefilled issue in your browser. You read it, edit it and press Submit
yourself; the application never posts it. The body holds the version, the OS, the last 60 lines of
the log and, if available, the previous crash marker (including a backtrace on Windows and Linux). Your home folder becomes `~`, the
catalog path becomes `<catalog>` and your account name becomes `<user>`. File names inside the
catalog stay, because a report without the failing file is usually useless. Details:
`docs/DIAGNOSTICS.md`.

## Update check

The standalone asks `https://api.github.com` for the newest published release of the project once,
three seconds after launch, and Settings → About → "Check for updates" asks again when pressed.
Both compare the release tag with the running version. The request carries the app version in its
`User-Agent` and the project name in the URL; it sends no catalog, file, path, machine or account
data. Only a genuinely newer release shows a dialog; a failed or equal check changes nothing and is
silent. The DAW plugin never checks. Download and release-notes links open in the browser and are
not fetched by the app.

## Training data: off by default

Settings → Library has "Contribute anonymous feedback to improve classification models". It is off
until you answer the question shown once at startup, and it sends nothing while it is off. Turning
it on sends confirmed examples so the classifier and later models can learn from real libraries.

What one example contains:

| Sent | Not sent, ever |
|---|---|
| 14 or 84 acoustic measurements of the sample, rounded to 0.001 | the audio, or any part of it |
| the type you set, and the tags you assign, and whether each is one of ours or yours | the file path, file name, folder name or pack name |
| key and tempo, when known | the file hash (it would reveal which files you own) |
| a random record id, the app version and `mac`/`win` | your name, computer name, e-mail or address |
| a random installation id, created when you opt in | your IP address (it is used for rate limiting and never stored) |

Only rows recorded from your own action are sent: a manual edit, or an AutoTag proposal you
reviewed and applied. A tag or type that the app applied without review is marked `auto` locally,
and rows written before the origin column existed are `legacy`; both stay on your computer and
never enter a batch. If you assign a tag without setting the type yourself, the record carries the
tags only; the app's own type guess is not sent as your confirmation. Tag history starts with this
version: tag assignments from older builds stay local and are not uploaded retroactively. The
preview shows exactly what a `user` row produces. A correction reuses the same record id, so the
newest version wins on the server. Clearing every confirmed label sends one explicit withdrawal
record and the export stops carrying that row.

Confirmations you make after opting in are included. Rows written by older versions of the app
have unknown origin and stay on your computer. A custom
tag is text you typed, so it is the one field that could carry something personal by accident: tags
that look like a path, an address or a URL are dropped, and tags are limited to 32 characters.

A batched request is one `POST` of at most 256 KB to `https://contribute.sampledicer.pro` (the
Worker code is in `services/contribute-worker/`), made on a background thread: about a minute after
the application starts, after you confirm a type or assign a tag, when you switch contribution on,
and otherwise about once a day. A request the server refuses is retried after ten minutes, then with
a growing pause up to six hours; the last result is written to the application log and shown in
Settings. Sending never blocks the interface, and a failed request changes nothing that is already
on your computer.

## What you can check and undo

- **What will be sent** in Settings shows the exact JSON of the next request.
- **Delete my contributed data** removes every batch stored under your installation id and issues a
  new id, so nothing can be linked to the old one. It also turns contribution off.
- The installation id can only be replaced by that deletion, so data never stays behind without a
  way to remove it.

Deletion reaches the stored batches immediately. A dataset or model that was already built and
released is rebuilt from the bucket each time, so the deleted data leaves the next release. A copy
somebody already downloaded cannot be recalled.

## What a released build contains

The dataset stays in the private bucket. A build ships three aggregate files and no example data:

- `resources/ml/global_prototypes.json` — up to eight short vectors of 14 numbers per label
  (types and tags) for the legacy schema-1 path;
- `resources/ml/global_model.json` — the schema-2 softmax layer: a weight matrix, a bias vector, a
  temperature and a precision table, plus its feature scaler. It carries no individual record;
- `resources/ml/learning_model.json` — a multi-label tag matrix over the approved built-in
  vocabulary, the isotonic tables that turn a local cosine into a stated precision, the support
  rules, and the provenance (dataset hash, per-label install and audio-group counts, tier).

The files carry no installation id, record id, path, file name or content hash. A shared label is
included only when it clears the floors in `docs/USER_DATA_LEARNING.md` (at least three installs and
ten independent audio groups for a tag; two installs and ten groups for a type). One installation
cannot put a label there. The internal acceptance build ships a `tier: internal` artifact that
exercises both learning paths; it is not a release-quality model and the report says so. A custom
type is not shipped this way; custom types are promoted only by the manual process in
`docs/TAG_PROMOTION.md`. Settings → About shows the date, the tier and the label count of the files
in the build. Because they are rebuilt from the bucket before each release, deleting your
contribution removes it from the next build; a copy already shipped cannot be recalled.

## Learning on your own computer

Local adaptation never uses the network and works while contribution is off. It reads the Type
you set or corrected and the tags you assigned or explicitly accepted in AutoTag. A scan, an
import, an unreviewed suggestion or an automatic assignment is not a positive example. Removing a
tag withdraws its evidence and suppresses it for that sample; clearing the Type withdraws that
example. The catalog keeps this evidence in `ml_tag_evidence` and `ml_tag_suppressions`; it never
leaves the machine. A model update or a rescan does not overwrite a manual Type or create a new tag.

A local label may change the shared type only when at least two independent audio groups and three
examples support it and its calibrated precision clears the rule in `learning_model.json`. A copy of
the same audio counts once. The app never compares a raw cosine with the model's probability: both
are mapped to the precision they actually carried. With no history, the shared model answers alone.

## Residual risk, stated plainly

The measurements are coarse but they are measurements: someone who has the vectors of a
commercial sample pack could match them and learn that an anonymous installation owns a sample from
that pack. No installation id is connected to a person, an address or a computer, and audio is
never sent, so the app accepts this risk. It is the only way to learn from real libraries without
collecting the libraries themselves.
