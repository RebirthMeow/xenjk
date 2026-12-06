"""Where a tool finds the game and the checkout's local folders, from the main checkout or any worktree.

A worktree (.claude/worktrees/<name>, .codex-research/wt-<name>) has none of the main checkout's untracked folders
(game_directory, movie assets, .codex-research), so each lookup takes the nearest one at or above this file.

    XENJK_GAMEDATA       the game directory (default: the nearest game_directory/Jedi Academy/GameData)
    XENJK_EVA_EXTRACT    the EVA Battlefields extraction (default: the nearest exctractionD/eva/out)
"""
import os
from pathlib import Path

CHECKOUT = Path(__file__).resolve().parents[1]


def find_up(*parts):
    """<dir>/<parts> for the nearest dir at or above the checkout that has it; the checkout's own when none does"""
    rel = Path(*parts)
    for root in (CHECKOUT, *CHECKOUT.parents):
        if (root / rel).exists():
            return root / rel
    return CHECKOUT / rel


def gamedata():
    env = os.environ.get('XENJK_GAMEDATA')
    return Path(env) if env else find_up('game_directory', 'Jedi Academy', 'GameData')


def research(*parts):
    """a path under the main checkout's .codex-research"""
    return find_up('.codex-research').joinpath(*parts)


def movie_assets(*parts):
    return find_up('movie assets').joinpath(*parts)


def eva_extract():
    env = os.environ.get('XENJK_EVA_EXTRACT')
    return Path(env) if env else find_up('exctractionD', 'eva', 'out')
