" A single plugin for Vim and Neovim. Keep key choices in the user's config.
if exists('g:loaded_lightpad_build') || exists(':LightpadBuild') == 2
  finish
endif
let g:loaded_lightpad_build = 1

function! s:Build() abort
  " Respect the current buffer's compiler, makeprg and errorformat.
  make!
  cwindow
endfunction

command! LightpadBuild call <SID>Build()
nnoremap <silent> <Plug>(LightpadBuild) :<C-U>LightpadBuild<CR>
