{
  description = "Leave Now: Pebble Time 2 commute app";

  inputs = {
    pebble.url = "github:pebble-dev/pebble.nix";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs =
    { pebble, flake-utils, ... }:
    flake-utils.lib.eachDefaultSystem (system: {
      # pebble tool, ARM toolchain, Pebble QEMU emulator
      devShell = pebble.pebbleEnv.${system} { };
    });
}
