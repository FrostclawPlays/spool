{
  description = "Spool, a native Linux media player built on Qt 6, libmpv, and FFmpeg";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.05";

  outputs =
    { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = nixpkgs.lib.genAttrs systems;
    in
    {
      packages = forAllSystems (
        system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          spool = pkgs.qt6Packages.callPackage ./nix/package.nix { };
        in
        {
          inherit spool;
          default = spool;
        }
      );

      # For NixOS and Home Manager: nixpkgs.overlays = [ spool.overlays.default ];
      overlays.default = final: _prev: {
        spool = final.qt6Packages.callPackage ./nix/package.nix { };
      };

      devShells = forAllSystems (
        system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in
        {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.spool ];
            packages = [ pkgs.gdb ];
          };
        }
      );
    };
}
