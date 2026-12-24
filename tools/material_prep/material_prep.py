"""ORIGENESIS Material Prep: no arguments opens the window, arguments run the command line."""
import sys

if __name__ == "__main__":
    if len(sys.argv) > 1:
        from matprep import cli
        sys.exit(cli.main(sys.argv[1:]))
    from matprep import gui
    gui.run()
