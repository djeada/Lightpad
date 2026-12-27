Any and all contributions are appreciated.

* You can fork this repository by pressing the fork button at the top of the page. This will duplicate the repository in your account.

* Clone **your fork** (replace `<your-username>` with your GitHub username), then enter the checkout:

```bash
git clone https://github.com/<your-username>/Lightpad.git
cd Lightpad
```

* Add this repository as the `upstream` remote, so you can keep your fork up to date:

```bash
git remote add upstream https://github.com/djeada/Lightpad.git
git remote -v
```

  `git remote -v` should show your fork as `origin` and `djeada/Lightpad` as `upstream`. You push to `origin` (your fork); you do not need write access to `upstream`.

* Create a new branch from an up-to-date `master`:

```bash
git fetch upstream
git checkout master
git merge --ff-only upstream/master
git checkout -b your-new-branch-name
```

* Build Lightpad and run the tests by following the existing [build instructions](README.md#build-from-source), which cover the dependencies, the CMake build and the test command for each platform.

* Once you have made your updates, commit them and push the branch to your fork:

```bash
git add <file>
git commit -m "Describe your change"
git push origin your-new-branch-name
```

* Open a pull request on GitHub: choose `djeada/Lightpad` and its `master` branch as the **base**, and your fork (`<your-username>/Lightpad`) with `your-new-branch-name` as the **head**. Describe your change in the pull request so it can be reviewed and merged into `master`.
