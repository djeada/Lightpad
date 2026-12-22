#include "latexsyntaxplugin.h"

QStringList LatexSyntaxPlugin::getSectioningCommands() {
  return {"part",          "chapter",   "section",     "subsection",
          "subsubsection", "paragraph", "subparagraph"};
}

QStringList LatexSyntaxPlugin::getEnvironmentNames() {
  return {"document",    "figure",      "table",       "equation",
          "align",       "align*",      "enumerate",   "itemize",
          "description", "tabular",     "array",       "math",
          "displaymath", "verbatim",    "quote",       "quotation",
          "center",      "flushleft",   "flushright",  "minipage",
          "abstract",    "theorem",     "proof",       "lemma",
          "corollary",   "definition",  "example",     "remark",
          "note",        "proposition", "tikzpicture", "frame",
          "block",       "columns",     "column",      "thebibliography",
          "appendix",    "lstlisting",  "minted",      "algorithmic",
          "algorithm",   "cases",       "matrix",      "pmatrix",
          "bmatrix",     "vmatrix",     "Vmatrix",     "gather",
          "gather*",     "multline",    "multline*",   "split",
          "flalign",     "flalign*",    "eqnarray",    "eqnarray*",
          "subequations"};
}

QStringList LatexSyntaxPlugin::getTextFormattingCommands() {
  return {"textbf",   "textit",   "texttt",       "textrm",    "textsf",
          "textsc",   "textsl",   "emph",         "underline", "textcolor",
          "colorbox", "fbox",     "mbox",         "makebox",   "framebox",
          "parbox",   "footnote", "footnotetext", "marginpar"};
}

QStringList LatexSyntaxPlugin::getMathCommands() {
  return {"frac",      "sqrt",      "sum",        "prod",      "int",
          "oint",      "lim",       "infty",      "partial",   "nabla",
          "alpha",     "beta",      "gamma",      "delta",     "epsilon",
          "zeta",      "eta",       "theta",      "iota",      "kappa",
          "lambda",    "mu",        "nu",         "xi",        "pi",
          "rho",       "sigma",     "tau",        "upsilon",   "phi",
          "chi",       "psi",       "omega",      "Gamma",     "Delta",
          "Theta",     "Lambda",    "Xi",         "Pi",        "Sigma",
          "Phi",       "Psi",       "Omega",      "sin",       "cos",
          "tan",       "log",       "ln",         "exp",       "max",
          "min",       "sup",       "inf",        "det",       "dim",
          "mod",       "gcd",       "lcm",        "deg",       "hom",
          "ker",       "arg",       "left",       "right",     "big",
          "Big",       "bigg",      "Bigg",       "cdot",      "cdots",
          "ldots",     "vdots",     "ddots",      "times",     "div",
          "pm",        "mp",        "leq",        "geq",       "neq",
          "approx",    "equiv",     "sim",        "simeq",     "cong",
          "subset",    "supset",    "subseteq",   "supseteq",  "in",
          "notin",     "cup",       "cap",        "setminus",  "emptyset",
          "forall",    "exists",    "neg",        "land",      "lor",
          "implies",   "iff",       "rightarrow", "leftarrow", "Rightarrow",
          "Leftarrow", "mapsto",    "to",         "hat",       "bar",
          "vec",       "dot",       "ddot",       "tilde",     "overline",
          "underline", "overbrace", "underbrace", "mathbf",    "mathit",
          "mathrm",    "mathsf",    "mathtt",     "mathcal",   "mathbb",
          "mathfrak"};
}

QStringList LatexSyntaxPlugin::getReferenceCommands() {
  return {"label",         "ref",
          "eqref",         "pageref",
          "cite",          "citep",
          "citet",         "citealp",
          "citealt",       "citeauthor",
          "citeyear",      "nocite",
          "bibliography",  "bibliographystyle",
          "addbibresource"};
}

QStringList LatexSyntaxPlugin::getPackageCommands() {
  return {"usepackage",
          "RequirePackage",
          "documentclass",
          "input",
          "include",
          "includeonly",
          "includegraphics",
          "graphicspath",
          "newcommand",
          "renewcommand",
          "newenvironment",
          "renewenvironment",
          "DeclareMathOperator",
          "setlength",
          "addtolength",
          "setcounter",
          "addtocounter",
          "newcounter",
          "newtheorem",
          "theoremstyle",
          "pagestyle",
          "thispagestyle"};
}

QStringList LatexSyntaxPlugin::keywords() const {
  QStringList all;

  for (const QString &cmd : getSectioningCommands()) {
    all << ("\\" + cmd);
    all << ("\\" + cmd + "*");
  }

  for (const QString &cmd : getPackageCommands()) {
    all << ("\\" + cmd);
  }

  for (const QString &cmd : getTextFormattingCommands()) {
    all << ("\\" + cmd);
  }

  for (const QString &cmd : getMathCommands()) {
    all << ("\\" + cmd);
  }

  for (const QString &cmd : getReferenceCommands()) {
    all << ("\\" + cmd);
  }

  for (const QString &env : getEnvironmentNames()) {
    all << ("\\begin{" + env + "}");
    all << ("\\end{" + env + "}");
  }

  all << "\\item" << "\\maketitle" << "\\tableofcontents" << "\\listoffigures"
      << "\\listoftables" << "\\newpage" << "\\clearpage" << "\\pagebreak"
      << "\\linebreak" << "\\noindent" << "\\hspace" << "\\vspace" << "\\hfill"
      << "\\vfill" << "\\centering" << "\\raggedright" << "\\raggedleft"
      << "\\tiny" << "\\scriptsize" << "\\footnotesize" << "\\small"
      << "\\normalsize" << "\\large" << "\\Large" << "\\LARGE" << "\\huge"
      << "\\Huge" << "\\caption" << "\\title" << "\\author" << "\\date"
      << "\\thanks" << "\\appendix" << "\\printbibliography";

  return all;
}
