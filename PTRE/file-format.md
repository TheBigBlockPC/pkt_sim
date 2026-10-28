# PKT / PKA byte-format behavioral specification

## Scope

This is Agent A's interoperability specification. It describes the observable
mapping from save-file bytes to decompressed document data. It intentionally
omits original function names, register states, addresses, instruction listings,
implementation source, and analysis-tool output.

The investigated package version is 8.2.2, Linux amd64. The independently supplied
enterprise example reports producer version 9.0.0.0810 in its document and uses
the same authenticated envelope. This demonstrates decoding compatibility for
that example, not complete simulator compatibility between application versions.

Three input profiles have been established:

| Profile | Input form | Authentication |
| --- | --- | --- |
| Plain | Complete XML document | None |
| Modern | Outer byte transform around a Twofish-EAX envelope containing an inner transformed compressed document | 16-byte EAX tag |
| Legacy | Inner transformed compressed document, without the outer transform or EAX layer | None |

An extension or producer-version string is insufficient to select a profile.
There is no established fixed cleartext magic for the modern/legacy forms.
Activity and ordinary network saves share the same byte-format profiles.

## Plain document behavior

A file containing a complete document may be interpreted directly. Recognized
root names are case-sensitive:

- `PACKETTRACER`
- `PACKETTRACER_ACTIVITY`
- `PACKETTRACER5`
- `PACKETTRACER5_ACTIVITY`

The historical roots have no numeric suffix. Recognition of a historical root
does not establish complete knowledge of its version-specific semantics.

## Modern decoding

Indices start at zero. XOR operates on bytes. Whenever an arithmetic mask is
used, retain its low eight bits, equivalently reduce modulo 256.

Let the original file have N bytes. Form an intermediate envelope of N bytes.
For envelope position i:

- Read the original file byte at position N minus 1 minus i.
- XOR that byte with the low eight bits of N multiplied by (1 minus i).
- Store the result at envelope position i.

The N in this definition is the complete original file length, including the
encrypted-envelope authentication tag. Reversing and applying the position mask
in a different order changes the result.

Interpret the intermediate envelope as ciphertext followed by a 16-byte tag.
The ciphertext may have an arbitrary byte length; no block-padding bytes are
specified. Authenticate/decrypt with these parameters:

| Parameter | Required value |
| --- | --- |
| Block cipher | Twofish |
| Key length | 16 bytes, 128 bits |
| Key bytes, hexadecimal | `89898989898989898989898989898989` |
| Mode | EAX |
| Nonce length | 16 bytes |
| Nonce bytes, hexadecimal | `10101010101010101010101010101010` |
| Associated data | Empty byte sequence |
| Tag length | 16 bytes |
| Tag placement | After ciphertext, before the outer byte transformation |

Tag verification is a full 16-byte comparison. Do not expose unauthenticated
plaintext as a successful modern result.

For independent mode interoperability, the EAX tag equals the XOR of three
Twofish-CMAC results. The CMAC input for each result begins with fifteen zero
bytes and a one-byte domain identifier, followed by its data:

| Domain identifier | Data |
| --- | --- |
| 0 | Nonce |
| 1 | Associated data, empty here |
| 2 | Ciphertext |

The nonce-domain CMAC is also the initial 128-bit big-endian CTR counter. Each
successive counter block increments this integer by one modulo 2 to the power
128. Apply only the required number of keystream bytes to the ciphertext.
Standard 128-bit CMAC subkey reduction uses the polynomial constant 0x87.
These details define interoperability, not a required implementation strategy.

Let the authenticated plaintext have L bytes. For position i, XOR its byte with
the low eight bits of (L minus i). This is an in-place-position transformation;
it does not reverse the sequence. For a modern file L is N minus 16.

The resulting buffer uses the following compression framing:

| Byte range | Meaning |
| --- | --- |
| First four bytes | Unsigned decompressed byte count, big-endian |
| Remaining bytes | A zlib-wrapped DEFLATE stream with its zlib checksum |

Decompress the zlib stream. The result is the complete document payload. This is
neither raw DEFLATE nor gzip nor a ZIP container. No extra serialized array
length or UTF-16 string header precedes the four-byte compression prefix.

## Legacy decoding and profile selection

When modern envelope authentication fails, a legacy candidate can be tested
against the original input bytes. Let L be the original input length, XOR each
byte at position i with the low eight bits of (L minus i), then interpret the
result using the same four-byte-size-plus-zlib compression framing.

A successful legacy result must have a valid decompressed document, not merely
bytes that happen to resemble a compression prefix. Do not label it EAX
authenticated. If modern authentication succeeds but its inner payload is
malformed, report that malformed result rather than treating it as successful
legacy data.

Plain XML, successful modern authentication, and successful legacy decoding are
separate outcomes. Expose which profile succeeded.

## Document preservation and text compatibility

The decompressed payload is authoritative. Preserve it exactly even if a derived
XML representation normalizes entity spellings, quote styles or empty-element
syntax. Preserve child order, repeated names, attributes, text and mixed-content
tails. Empty nodes, absent nodes and textual false/zero values are distinct.

Six investigated network examples contain literal byte 0x03 in configuration
banner text. The byte is a banner delimiter but is prohibited in strict XML 1.0.
An extraction implementation must not silently delete it. Preserve the original
payload and either preserve this value in a derived representation or return an
explicit XML compatibility diagnostic. No specific parser workaround is required.
Its acceptance by a particular original XML runtime was not dynamically verified.
Arbitrary malformed markup and NUL bytes have no established repair semantics.

Three historical byte-sequence deletions were observed in one compatibility path:

| Hexadecimal sequence | Replacement |
| --- | --- |
| `efbf82efbe82` | Empty |
| `efbf83efbe83` | Empty |
| `efbe98efbe94` | Empty |

Their intended character-encoding purpose is unknown. They were unnecessary for
the tested corpus. If supported, treat them as an explicit compatibility policy
for a derived document; retain the exact decompressed bytes independently.
Do not generalize these deletions to other characters.

## Independent parser robustness requirements

The following are requirements for the new implementation, not assertions of
identical historical error handling:

- Bound input size and actual decompression output, including false size prefixes.
- Validate zlib completion, checksum and decompressed length against its prefix.
- Reject unexpected trailing/concatenated streams unless explicitly documented as
  a separate compatibility feature.
- Prevent document entity declarations or external resources from causing
  expansion, filesystem reads, or network requests.
- Keep unknown document branches and opaque serialized values intact.
- Do not execute extracted scripts or open paths referenced inside documents.
- Do not overwrite source input files as part of decoding.

An initial configurable 512 MiB input/payload ceiling is reasonable. The value is
an application policy, not a binary-format constant.

## Input/output validation facts supplied by Agent A

These are numerical/hash expectations, not copies of original fixtures or code.
Agent A can validate candidate implementations against the retained fixtures.

### Enterprise network

| Item | Expectation |
| --- | --- |
| Input bytes | 76,449 |
| Input SHA-256 | `7e8248ae36e1f218fa60d08c3401b689e396c09321402829e5217fdeb66fc648` |
| Successful profile | Modern, EAX tag verifies |
| Envelope bytes | 76,449 |
| Ciphertext / authenticated plaintext bytes | 76,433 |
| Compressed buffer including prefix | 76,433 |
| zlib stream bytes | 76,429 |
| Decompressed payload bytes | 1,332,298 |
| Payload SHA-256 | `1cecc24d9bccdffb988afe316e07d7d42bff4876c95df85ba64236e50f543447` |
| Four-byte size prefix | `0014544a` |
| Observed zlib first two bytes | `789c` |
| Verified authentication tag | `345b6431150173cb463141e99ff5c9c9` |
| Root | `PACKETTRACER5` |
| Producer version | `9.0.0.0810` |
| Devices / cable links | 29 / 21 |
| Resolved cable endpoint references | 42 of 42 |
| Running configurations | 4 |
| Command log entries | 260 |

Additional intermediate SHA-256 expectations:

| Stage | SHA-256 |
| --- | --- |
| Envelope after outer transform | `4da8c3bad87d5dc341ad95f5cf96ab35eae15126c6841dc1fb986be0bbe9a8cb` |
| Authenticated plaintext | `41b64123acb386482eb0d5fe181d86dc76416a62383adaef80d9a7a2a48eff58` |
| Compressed buffer after inner transform | `4f835ffc570f91c8ed1de29fdbd857381e6c9092b9f890eb4df6fd773b3bd475` |

### Activity examples

| Example identifier | Input bytes | Profile | Payload bytes | User / initial / answer device counts |
| --- | ---: | --- | ---: | --- |
| sokoban | 161,620 | Modern, tag verifies | 3,095,027 | 34 / 34 / 2 |
| mqttdemo | 770,770 | Legacy | 4,863,413 | 3 / 3 / 3 |

Both activity examples use root `PACKETTRACER5_ACTIVITY` and version
`8.1.0.0432`. The identical producer version despite different profiles is one
reason not to select a byte profile from producer version alone.

Across the retained packaged sample directory, Agent A recovered all 265 PKT/PKA
payloads: 245 modern and 20 legacy. These observations do not establish support
for every historical or future save-file version.
