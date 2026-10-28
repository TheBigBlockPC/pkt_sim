# PKA activity document behavioral specification

## Container

PKA shares the byte envelope described in `file-format.md`. After decompression,
it is one XML document. Network snapshots are child elements in this document,
not independently encrypted blobs, ZIP entries, or binary length-table entries.
Recognized activity roots are `PACKETTRACER5_ACTIVITY` and the historical
`PACKETTRACER_ACTIVITY`.

An illustrative serialized shape is:

```xml
<PACKETTRACER5_ACTIVITY>
  <VERSION>producer-version</VERSION>
  <PACKETTRACER5 />
  <PACKETTRACER5 />
  <PACKETTRACER5 />
  <COMPARISONS />
  <INITIALSETUP />
  <LOCKINGTREE />
  <OPTIONS />
  <ACTIVITY />
</PACKETTRACER5_ACTIVITY>
```

This is a structural example, not a complete minimal valid activity.

## Network order

Matching direct network-child occurrence order is significant:

| Occurrence | Meaning |
| --- | --- |
| First | User/current work network |
| Second | Initial/reset network |
| Third | Answer/reference network |

Each current-format network child is `PACKETTRACER5`; historical counterparts use
`PACKETTRACER`. Match element names case-sensitively. Preserve every occurrence,
including any additional/unknown snapshots, without dictionary-collapsing equal
names. Each network has its own device identities and nested document state;
retain that snapshot context when exposing derived objects.

The network fields are described in `xml-data-model.md`. Do not assume the user,
initial and answer states have the same number of devices or identical IDs.

## Activity-level sections

Preserve these named sections when present, including all unknown descendants:

| Section | Observed purpose |
| --- | --- |
| `VERSION` | Producer-version metadata |
| `OBJECT_LOCATIONS` | Physical object/location index; `INDEX` attribute may be present |
| `LOCKINGTREE` | Interface restrictions and saved locking state |
| `OPTIONS` | Saved preferences and activity options |
| `ACTIVITY` | Timer, author-edit password metadata, instructions and notes |
| `VARIABLE_MANAGER` | Seed/number/string/IP/variable pools |
| `OVERALL_INCOMPLETE_FEEDBACK` | Incomplete-feedback text |
| `OVERALL_COMPLETE_FEEDBACK` | Complete-feedback text |
| `UNLOCK_ASSESSMENT_ITEM_PERCENT` | Numeric unlock threshold |
| `DYNAMIC_PERCENTAGE_FEEDBACK` | Feedback enabled state and numeric `TYPE` attribute |
| `USER_PROFILE_LOCKED` | Profile-lock state |
| `COMPONENT_LIST` | Component categories; observed delimiter is comma followed by space |
| `CLEAN_ACTIVITY` | Clean-activity state |
| `START_TIMESTAMP` | Text format `yyyy-MM-dd hh:mm:ss` |
| `SCRIPT_MODULE` | Activity script/interface metadata and embedded payloads |
| `AUTHOR` | Author information |
| `CEPS` | External application/IPC saved state |
| `ACTIVITY_SCRIPTS` | Script entries with `ID` and `CONTENT` |
| `USER_PROFILE_NOGUEST` | Guest-profile constraint |
| `ACTIVITY_DATABASE` | Saved activity database content |
| `EXT_PORT_MGR` | External-port-manager state |
| `COMPARISONS` | Assessment tree |
| `INITIALSETUP` | Initial-state tree and load-initial-tree state |

Optionality varies by section/version. The observed activities omit
`START_TIMESTAMP`, `ACTIVITY_SCRIPTS` and `ACTIVITY_DATABASE`; absence alone is
not evidence of a broken decoder. No universal required-section schema has been
established.

## Assessment, initial and locking trees

Observed assessment/initial trees use recursive `NODE` elements containing
`NAME`, `ID`, `COMPONENTS`, `POINTS` and child `NODE` elements. `NAME` attributes
include `eclass`, `checkType`, `headNode`, `nodeValue`, `variableEnabled`,
`variableName`, `incorrectFeedback`, `overrideDBGrading`, `obfuscateName` and
sometimes `translate`. Preserve attribute spellings, values and order of child
nodes. `LOAD_INIT_TREE` is another initial-state field.

Locking-tree nodes have `on` attributes plus `ID`, `TEXT` and nested `NODE`s.
The enclosing `LOCKINGTREE` can have an `enabled` attribute.

Numeric comparator/class/check-type meanings and older-version conversion rules
are not fully established. Preserving the raw structure is supported;
implementing a grading engine from these observations is not.

## Activity state and inert content

Observed `ACTIVITY` attributes include `PASS`, `VALUE`, `TIMERTYPE`,
`COUNTDOWNMS`, `COUNTDOWNLEFT`, `ELAPSED`, `ENABLED`, `COUNTDOWN_EXPIRED`, and
`FORWARD_ANS_SIM_MS`. Keep their original strings. Different fields use different
boolean conventions, including `yes`/`no`, `true`/`false`, and numeric values.
Timer-like names do not establish every historical unit/interpretation.

`ACTIVITY/INSTRUCTIONS/PAGE` contains XML-escaped HTML text. Page attributes
include `enable_tab`, `layout`, `title`, `tabify`, and `translate`. The HTML can
contain scripts; do not execute it. User notes appear under
`ACTIVITY/INSTRUCTION_DIALOG/USER_NOTES`, including `isDirty` and `tabify`.

Observed `SCRIPT_MODULE` sections include `PT_APP_META`, `PASSWORD`,
`OPEN_IF_DENIED`, `SCRIPTS/SCRIPT/ID`, base64 `CONTENT`, `INTERFACES`,
`NEW_DEVICE_CUSTOM_INTERFACES`, and optional script data stores. Nonempty
`PIXMAPBANK/IMAGE/IMAGE_CONTENT` fields in one activity contain base64 image data.
Keep original encodings and decoded bytes, without interpreting them as trusted
executable content.

Activity author-edit password fields are separate from the outer save codec.
No user-specific password is required for the documented byte decoding.
The complete range of historical password representations remains unknown;
this specification makes no password-cracking or author-edit emulation claim.

## Limits

These requirements describe container recovery, snapshot order and saved data
preservation. They do not specify network simulation, grading-runtime behavior,
every device type, every historical migration, or loading a newer-version model
into an older application. Do not silently invent those semantics.
