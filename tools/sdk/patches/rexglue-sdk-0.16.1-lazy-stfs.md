# filesystem: follow an STFS file's block chain when the file is first read

Pull request text for rexglue-sdk, for `rexglue-sdk-0.16.1-lazy-stfs.patch` (against v0.16.1,
62ca06cdb).

## Problem

`Container::Open` walks the block chain of every file in an STFS package while it parses the
file table (`ParseSTFS`). Each step of a chain can read a hash table, so a large package costs a
read of every hash table it has: about 5,600 scattered 4 KB reads for a 3.7 GB Rock Band DLC
pack. On a hard disk or a network share those reads are seeks, and mounting one pack took about
20 s (measured on a share backed by a hard disk: 17.8-24.3 s cold per pack, whether the reads
were issued one at a time or 32 at once). A title that mounts its downloadable content at boot
waits minutes before it can show it: with 37 such packs, Rock Band 3 opened 7-10 of them in
75 s.

## Change

- `ParseSTFS` takes an optional `STFSChains*`. With it, a file entry's first block and block count
  are recorded instead of its chain being followed; without it, parsing is as before.
- `STFSChains` (container_parse.h, stfs.cpp) follows a recorded chain the first time it's asked
  (`Resolve`), filling the node's extents, under its own mutex; a broken chain is kept as an error
  and returned to every later read. `STFSReader` moves out of the anonymous namespace for it,
  unchanged.
- `Container` keeps the chains of an STFS package and resolves a node in `Read` and `View` before
  using its extents. Nothing else reads `ContainerNode::extents` (the providers go through `Read`
  and `View`), and the public `ContainerNode` layout is unchanged.

The file table is still read and checked at open, so a package truncated inside its table still
fails to open (the existing "truncated" test). A damaged chain now fails only the file it belongs
to, at its first read, rather than the whole package.

## Test

`Container follows an STFS file's block chain when the file is read` (container_test.cpp) breaks
`big.bin`'s chain in the STFS fixture by pointing its first block's next block outside the
package: before the change `Container::Open` fails; after it the package opens, `a.txt` and
`folder\c.txt` read, and `big.bin`'s reads (both of them) and `View` report the damage.
`[container]`, `[filesystem]`, `[content]`, `[files]` and `[xcontent]` pass with the change as
without it.

## Measured in a title (Rock Band 3, band3)

37 DLC packs (87 GB) on a network share: all 37 mounted in about 10 s (before: 7-10 of them in
75 s); the song list showed 3,533 songs, and a song from a 3.7 GB pack loaded and played.
