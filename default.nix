# For users without flakes: nix-build, or nix-env -if .
{
  pkgs ? import <nixpkgs> { },
}:
pkgs.qt6Packages.callPackage ./nix/package.nix { }
